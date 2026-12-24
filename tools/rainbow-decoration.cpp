// SPDX-License-Identifier: GPL-3.0-only
// rainbow-decoration --fd N
// Carabiner's window decorations (tracker #1017, K21). Runs KDE's decoration plug-ins (KDecoration 3: Breeze,
// Aurorae) the way KWin's src/decorations/ does, outside the compositor, and talks to carabiner over the
// SOCK_SEQPACKET socket N with the messages in decoration_protocol.h. It is told a window's title, app id, size
// and state; it answers with borders, the drawn frame strips and the shadow (pixels in sealed memfds), the frame
// section under the pointer, whether a press hit a button, and the requests the buttons make. It never sees a
// client. Settings come from the same files KWin reads: kwinrc [org.kde.kdecoration2] and [Windows], kdeglobals
// (colours, the title font, double-click interval, drag distance), and are reread when those files change.
//
// Parts follow KWin 6.8 (GPL-2.0-or-later): DecorationBridge::init/initPlugin/loadMetaData/createDecoration and
// migrateAuroraeTheme (decorationbridge.cpp), DecoratedWindowImpl (decoratedwindow.cpp), SettingsImpl
// (settings.cpp), DecorationPalette::update/color (decorationpalette.cpp), DecorationRenderer (decorationitem.cpp)
// and the decoration parts of DecorationEventFilter (input.cpp).

#include "decoration_protocol.h"

#include <KColorScheme>
#include <KConfig>
#include <KConfigGroup>
#include <KPluginFactory>
#include <KPluginMetaData>
#include <KSharedConfig>

#include <KDecoration3/DecoratedWindow>
#include <KDecoration3/Decoration>
#include <KDecoration3/DecorationSettings>
#include <KDecoration3/DecorationShadow>
#include <KDecoration3/Private/DecoratedWindowPrivate>
#include <KDecoration3/Private/DecorationBridge>
#include <KDecoration3/Private/DecorationSettingsPrivate>

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHoverEvent>
#include <QIcon>
#include <QImage>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <memory>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

const QString s_pluginDirectory = QStringLiteral("org.kde.kdecoration3");
const QString s_configGroup = QStringLiteral("org.kde.kdecoration2");  // KWin keeps the old group name
const QString s_defaultPlugin = QStringLiteral("org.kde.breeze");
const QString s_fallbackPlugin = QStringLiteral("org.kde.kwin.aurorae");

int g_fd = -1;

void fail(const char *what) {
    std::fprintf(stderr, "rainbow-decoration: %s\n", what);
    std::exit(1);
}

// Sends one message, with fd attached when fd >= 0. Carabiner reads promptly; a write error means it is gone.
void sendPacket(const void *data, size_t size, int fd = -1) {
    struct iovec iov = {const_cast<void *>(data), size};
    char control[CMSG_SPACE(sizeof(int))] = {};
    struct msghdr msg = {};
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    if (fd >= 0) {
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    for (;;) {
        if (sendmsg(g_fd, &msg, MSG_NOSIGNAL) >= 0) return;
        if (errno == EINTR) continue;
        fail("carabiner closed the connection");
    }
}

// A memfd of at least `size` bytes that can't shrink, as carabiner requires.
int sealedMemfd(size_t size) {
    const int fd = memfd_create("rainbow-decoration", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return -1;
    if (ftruncate(fd, static_cast<off_t>(size)) != 0 || fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int ceilInt(qreal value) {
    return value <= 0 ? 0 : static_cast<int>(std::ceil(value - 1e-6));
}

int clampBorder(qreal value) {
    return std::clamp(ceilInt(value), 0, RDP_MAX_BORDER);
}

// --- Settings, as KWin's SettingsImpl and DecorationBridge read them --------------------------------------------

struct ButtonName {
    KDecoration3::DecorationButtonType type;
    QChar letter;
};

const ButtonName s_buttonNames[] = {
    {KDecoration3::DecorationButtonType::Menu, QLatin1Char('M')},
    {KDecoration3::DecorationButtonType::ApplicationMenu, QLatin1Char('N')},
    {KDecoration3::DecorationButtonType::OnAllDesktops, QLatin1Char('S')},
    {KDecoration3::DecorationButtonType::ContextHelp, QLatin1Char('H')},
    {KDecoration3::DecorationButtonType::Minimize, QLatin1Char('I')},
    {KDecoration3::DecorationButtonType::Maximize, QLatin1Char('A')},
    {KDecoration3::DecorationButtonType::Close, QLatin1Char('X')},
    {KDecoration3::DecorationButtonType::KeepAbove, QLatin1Char('F')},
    {KDecoration3::DecorationButtonType::KeepBelow, QLatin1Char('B')},
    {KDecoration3::DecorationButtonType::ExcludeFromCapture, QLatin1Char('E')},
    {KDecoration3::DecorationButtonType::Spacer, QLatin1Char('_')},
};

QList<KDecoration3::DecorationButtonType> buttonsFromString(const QString &text) {
    QList<KDecoration3::DecorationButtonType> buttons;
    for (const QChar c : text) {
        for (const ButtonName &name : s_buttonNames) {
            if (name.letter == c) buttons << name.type;
        }
    }
    return buttons;
}

KDecoration3::BorderSize borderSizeFromString(const QString &name) {
    using KDecoration3::BorderSize;
    static const std::pair<const char *, BorderSize> sizes[] = {
        {"None", BorderSize::None}, {"NoSides", BorderSize::NoSides}, {"Tiny", BorderSize::Tiny},
        {"Normal", BorderSize::Normal}, {"Large", BorderSize::Large}, {"VeryLarge", BorderSize::VeryLarge},
        {"Huge", BorderSize::Huge}, {"VeryHuge", BorderSize::VeryHuge}, {"Oversized", BorderSize::Oversized},
    };
    for (const auto &size : sizes) {
        if (name == QLatin1String(size.first)) return size.second;
    }
    return BorderSize::Normal;  // nonsense values count as Normal, as in KWin
}

struct Config {
    bool noPlugin = false;
    QString plugin;
    QString theme;  // as written; the plug-in's default theme fills in when empty
    bool showToolTips = true;
    QList<KDecoration3::DecorationButtonType> left, right;
    bool closeOnDoubleClickOnMenu = false;
    bool borderSizeAuto = true;
    QString borderSize;
    QFont font;
    QFont toolTipFont;
    uint32_t doubleClickMsec = 400;
    uint32_t dragDistance = 10;
    uint32_t titlebarDoubleClick = RDP_DOUBLE_CLICK_MAXIMIZE;
    QString iconTheme;
};

Config readConfig() {
    Config config;
    KSharedConfig::Ptr kwinrc = KSharedConfig::openConfig(QStringLiteral("kwinrc"), KConfig::FullConfig);
    kwinrc->reparseConfiguration();
    const KConfigGroup deco = kwinrc->group(s_configGroup);
    config.noPlugin = deco.readEntry("NoPlugin", false);
    config.plugin = deco.readEntry("library", s_defaultPlugin);
    config.theme = deco.readEntry("theme", QString());
    // KWin's migrateAuroraeTheme, without writing the change back: SVG Aurorae themes need Aurorae v2.
    if (config.theme.startsWith(QLatin1String("__aurorae__svg__")) && config.plugin == s_fallbackPlugin) {
        config.plugin = QStringLiteral("org.kde.kwin.aurorae.v2");
    }
    config.showToolTips = deco.readEntry("ShowToolTips", true);
    config.left = buttonsFromString(deco.readEntry("ButtonsOnLeft", QStringLiteral("MSE")));
    config.right = buttonsFromString(deco.readEntry("ButtonsOnRight", QStringLiteral("HIAX")));
    config.closeOnDoubleClickOnMenu = deco.readEntry("CloseOnDoubleClickOnMenu", false);
    config.borderSizeAuto = deco.readEntry("BorderSizeAuto", true);
    config.borderSize = deco.readEntry("BorderSize", QStringLiteral("Normal"));
    const QString command = kwinrc->group(QStringLiteral("Windows"))
        .readEntry("TitlebarDoubleClickCommand", QStringLiteral("Maximize"));
    if (command.startsWith(QLatin1String("Maximize"))) {
        config.titlebarDoubleClick = RDP_DOUBLE_CLICK_MAXIMIZE;
    } else if (command == QLatin1String("Minimize")) {
        config.titlebarDoubleClick = RDP_DOUBLE_CLICK_MINIMIZE;
    } else if (command == QLatin1String("Close")) {
        config.titlebarDoubleClick = RDP_DOUBLE_CLICK_CLOSE;
    } else {
        // Shade, Lower and the others have no counterpart here yet.
        config.titlebarDoubleClick = RDP_DOUBLE_CLICK_NOTHING;
    }

    KSharedConfig::Ptr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"), KConfig::FullConfig);
    globals->reparseConfiguration();
    // The title font: what KDE's platform theme gives KWin as QFontDatabase::TitleFont.
    QFont defaultFont(QStringLiteral("Noto Sans"), 10);
    defaultFont.setBold(true);
    config.font = globals->group(QStringLiteral("WM")).readEntry("activeFont", defaultFont);
    // QToolTip's font: KDE's platform theme gives Qt the general font for it.
    config.toolTipFont = globals->group(QStringLiteral("General")).readEntry("font", QFont(QStringLiteral("Noto Sans"), 10));
    const KConfigGroup kde = globals->group(QStringLiteral("KDE"));
    config.doubleClickMsec = static_cast<uint32_t>(std::clamp(kde.readEntry("DoubleClickInterval", 400), 100, 5000));
    config.dragDistance = static_cast<uint32_t>(std::clamp(kde.readEntry("StartDragDist", 10), 1, 200));
    config.iconTheme = globals->group(QStringLiteral("Icons")).readEntry("Theme", QStringLiteral("breeze"));
    return config;
}

// --- Colours, as KWin's DecorationPalette -----------------------------------------------------------------------

class Palette {
public:
    void update() {
        KSharedConfig::Ptr config = KSharedConfig::openConfig(QStringLiteral("kdeglobals"), KConfig::FullConfig);
        config->reparseConfiguration();
        m_palette = KColorScheme::createApplicationPalette(config);
        m_legacy = false;
        if (KColorScheme::isColorSetSupported(config, KColorScheme::Header)) {
            m_active = KColorScheme(QPalette::Normal, KColorScheme::Header, config);
            m_inactive = KColorScheme(QPalette::Inactive, KColorScheme::Header, config);
            return;
        }
        const KConfigGroup wm(config, QStringLiteral("WM"));
        if (!wm.exists()) {
            m_active = KColorScheme(QPalette::Normal, KColorScheme::Window, config);
            m_inactive = KColorScheme(QPalette::Inactive, KColorScheme::Window, config);
            return;
        }
        m_legacy = true;
        m_activeFrame = wm.readEntry("frame", m_palette.color(QPalette::Active, QPalette::Window));
        m_inactiveFrame = wm.readEntry("inactiveFrame", m_activeFrame);
        m_activeTitleBar = wm.readEntry("activeBackground", m_palette.color(QPalette::Active, QPalette::Highlight));
        m_inactiveTitleBar = wm.readEntry("inactiveBackground", m_activeTitleBar);
        m_activeForeground = wm.readEntry("activeForeground", m_palette.color(QPalette::Active, QPalette::HighlightedText));
        m_inactiveForeground = wm.readEntry("inactiveForeground", m_activeForeground.darker());
        m_warningForeground = KConfigGroup(config, QStringLiteral("Colors:Window"))
            .readEntry("ForegroundNegative", QColor(237, 21, 2));
    }

    QPalette palette() const { return m_palette; }

    QColor color(KDecoration3::ColorGroup group, KDecoration3::ColorRole role) const {
        using KDecoration3::ColorGroup;
        using KDecoration3::ColorRole;
        const bool active = group == ColorGroup::Active;
        const bool inactive = group == ColorGroup::Inactive;
        if (m_legacy) {
            switch (role) {
            case ColorRole::Frame:
                return active ? m_activeFrame : inactive ? m_inactiveFrame : QColor();
            case ColorRole::TitleBar:
                return active ? m_activeTitleBar : inactive ? m_inactiveTitleBar : QColor();
            case ColorRole::Foreground:
                return active ? m_activeForeground : inactive ? m_inactiveForeground
                    : group == ColorGroup::Warning ? m_warningForeground : QColor();
            default:
                return QColor();
            }
        }
        switch (role) {
        case ColorRole::Frame:
        case ColorRole::TitleBar:
            return active ? m_active.background().color() : inactive ? m_inactive.background().color() : QColor();
        case ColorRole::Foreground:
            if (active) return m_active.foreground().color();
            if (inactive) return m_inactive.foreground().color();
            if (group == ColorGroup::Warning) return m_inactive.foreground(KColorScheme::NegativeText).color();
            return QColor();
        default:
            return QColor();
        }
    }

private:
    QPalette m_palette;
    KColorScheme m_active, m_inactive;
    bool m_legacy = false;
    QColor m_activeFrame, m_inactiveFrame, m_activeTitleBar, m_inactiveTitleBar;
    QColor m_activeForeground, m_inactiveForeground, m_warningForeground;
};

class Helper;
Helper *g_helper = nullptr;

// One carabiner window.
struct Window {
    uint32_t id = 0;
    std::unique_ptr<QObject> holder;  // the decoration's parent, as KWin's Window is
    KDecoration3::Decoration *decoration = nullptr;
    rdp_window_state state = {};
    QString title, appId;
    QIcon icon;
    // Last borders sent, to send only changes.
    bool bordersSent = false;
    rdp_borders borders = {};
    // Drawing: one frame in flight at a time; damage meanwhile is drawn when carabiner is done with it.
    bool renderScheduled = false, inFlight = false, dirty = false;
    uint32_t serial = 0;
    int memfd = -1;
    size_t memfdSize = 0;
    bool hovering = false;

    qreal scale() const { return state.scale ? state.scale / qreal(RDP_SCALE_DENOMINATOR) : 1.0; }
    ~Window() {
        if (memfd >= 0) close(memfd);
    }
};

// --- KDecoration's view of a window (DecoratedWindowPrivate), as KWin's DecoratedWindowImpl -------------------------

class WindowImpl : public KDecoration3::DecoratedWindowPrivate {
public:
    WindowImpl(Window *window, KDecoration3::DecoratedWindow *client, KDecoration3::Decoration *decoration)
        : KDecoration3::DecoratedWindowPrivate(client, decoration), m_window(window) {}

    bool isActive() const override { return flag(RDP_STATE_ACTIVE); }
    QString caption() const override { return m_window->title; }
    bool isOnAllDesktops() const override { return flag(RDP_STATE_ON_ALL_DESKTOPS); }
    bool isShaded() const override { return false; }
    QIcon icon() const override { return m_window->icon; }
    bool isMaximized() const override { return isMaximizedHorizontally() && isMaximizedVertically(); }
    bool isMaximizedHorizontally() const override { return flag(RDP_STATE_MAXIMIZED_HORIZONTALLY); }
    bool isMaximizedVertically() const override { return flag(RDP_STATE_MAXIMIZED_VERTICALLY); }
    bool isKeepAbove() const override { return flag(RDP_STATE_KEEP_ABOVE); }
    bool isKeepBelow() const override { return flag(RDP_STATE_KEEP_BELOW); }
    bool isCloseable() const override { return flag(RDP_STATE_CLOSEABLE); }
    bool isMaximizeable() const override { return flag(RDP_STATE_MAXIMIZABLE); }
    bool isMinimizeable() const override { return flag(RDP_STATE_MINIMIZABLE); }
    bool providesContextHelp() const override { return false; }
    bool isModal() const override { return flag(RDP_STATE_MODAL); }
    bool isShadeable() const override { return false; }
    bool isMoveable() const override { return flag(RDP_STATE_MOVABLE); }
    bool isResizeable() const override { return flag(RDP_STATE_RESIZABLE); }
    qreal width() const override { return m_window->state.width; }
    qreal height() const override { return m_window->state.height; }
    QSizeF size() const override { return QSizeF(width(), height()); }
    QPalette palette() const override;
    QColor color(KDecoration3::ColorGroup group, KDecoration3::ColorRole role) const override;
    Qt::Edges adjacentScreenEdges() const override {
        Qt::Edges edges;
        const uint32_t e = m_window->state.adjacent_edges;
        if (e & RDP_EDGE_TOP) edges |= Qt::TopEdge;
        if (e & RDP_EDGE_LEFT) edges |= Qt::LeftEdge;
        if (e & RDP_EDGE_RIGHT) edges |= Qt::RightEdge;
        if (e & RDP_EDGE_BOTTOM) edges |= Qt::BottomEdge;
        return edges;
    }
    qreal scale() const override { return m_window->scale(); }
    qreal nextScale() const override { return m_window->scale(); }
    void requestShowToolTip(const QString &text) override;
    void requestHideToolTip() override;
    void requestClose() override { request(RDP_REQUEST_CLOSE); }
    void requestToggleMaximization(Qt::MouseButtons buttons) override {
        request(RDP_REQUEST_TOGGLE_MAXIMIZE, static_cast<uint32_t>(buttons.toInt()));
    }
    void requestMinimize() override { request(RDP_REQUEST_MINIMIZE); }
    void requestContextHelp() override { request(RDP_REQUEST_CONTEXT_HELP); }
    void requestToggleOnAllDesktops() override { request(RDP_REQUEST_TOGGLE_ON_ALL_DESKTOPS); }
    void requestToggleShade() override { request(RDP_REQUEST_TOGGLE_SHADE); }
    void requestToggleKeepAbove() override { request(RDP_REQUEST_TOGGLE_KEEP_ABOVE); }
    void requestToggleKeepBelow() override { request(RDP_REQUEST_TOGGLE_KEEP_BELOW); }
    void requestShowWindowMenu(const QRect &rect) override { request(RDP_REQUEST_SHOW_WINDOW_MENU, 0, rect); }
    QString windowClass() const override { return m_window->appId + QLatin1Char(' ') + m_window->appId; }
    bool hasApplicationMenu() const override { return false; }
    bool isApplicationMenuActive() const override { return false; }
    void showApplicationMenu(int actionId) override { (void)actionId; }
    void requestShowApplicationMenu(const QRect &rect, int actionId) override {
        (void)actionId;
        request(RDP_REQUEST_SHOW_APPLICATION_MENU, 0, rect);
    }

private:
    bool flag(uint32_t bit) const { return (m_window->state.flags & bit) != 0; }
    void request(uint32_t kind, uint32_t buttons = 0, const QRect &rect = QRect()) {
        rdp_request message = {};
        message.header = {RDP_REQUEST, m_window->id};
        message.kind = kind;
        message.buttons = buttons;
        message.rect = {rect.x(), rect.y(), rect.width(), rect.height()};
        sendPacket(&message, sizeof(message));
    }
    Window *m_window;
};

// --- Settings for the plug-in (DecorationSettingsPrivate), as KWin's SettingsImpl ---------------------------------

class SettingsImpl : public KDecoration3::DecorationSettingsPrivate {
public:
    explicit SettingsImpl(KDecoration3::DecorationSettings *parent);
    bool isOnAllDesktopsAvailable() const override { return false; }  // until virtual desktops do (#1017 D)
    bool isAlphaChannelSupported() const override { return true; }
    bool isCloseOnDoubleClickOnMenu() const override;
    QList<KDecoration3::DecorationButtonType> decorationButtonsLeft() const override;
    QList<KDecoration3::DecorationButtonType> decorationButtonsRight() const override;
    KDecoration3::BorderSize borderSize() const override;
    QFont font() const override;
};

class Bridge : public KDecoration3::DecorationBridge {
public:
    Bridge() : KDecoration3::DecorationBridge(nullptr) {}
    std::unique_ptr<KDecoration3::DecoratedWindowPrivate> createClient(KDecoration3::DecoratedWindow *client,
            KDecoration3::Decoration *decoration) override;
    std::unique_ptr<KDecoration3::DecorationSettingsPrivate> settings(KDecoration3::DecorationSettings *parent) override {
        return std::make_unique<SettingsImpl>(parent);
    }
};

class Helper {
public:
    Config config;
    Palette palette;
    QString recommendedBorderSize;
    QString defaultTheme;
    bool themes = false;
    QString loadedPlugin;
    std::unique_ptr<KPluginFactory> factory;
    std::unique_ptr<Bridge> bridge;
    std::shared_ptr<KDecoration3::DecorationSettings> settings;
    std::map<uint32_t, std::unique_ptr<Window>> windows;
    std::map<const QObject *, Window *> byHolder;
    QObject context;
    QFileSystemWatcher watcher;
    QTimer reloadTimer;
    std::map<QString, QDateTime> stamps;
    // Button tooltips, as KWin's DecoratedWindowImpl times them: shown after the style's wake-up delay
    // (SH_ToolTip_WakeUpDelay, 700 ms in QCommonStyle and Breeze), or after 20 ms while the last tooltip's
    // fall-asleep time (SH_ToolTip_FallAsleepDelay, 2000 ms) hasn't run out.
    QTimer toolTipWakeUp;
    QDeadlineTimer toolTipFallAsleep;
    uint32_t toolTipWindow = 0;
    QString toolTipText;
    bool toolTipShowing = false;

    void start() {
        toolTipWakeUp.setSingleShot(true);
        QObject::connect(&toolTipWakeUp, &QTimer::timeout, &context, [this] {
            toolTipFallAsleep.setRemainingTime(2000);
            showToolTipNow();
        });
        config = readConfig();
        palette.update();
        QIcon::setThemeName(config.iconTheme);
        QIcon::setFallbackThemeName(QStringLiteral("hicolor"));
        bridge = std::make_unique<Bridge>();
        loadPlugin();
        sendHello();
        watchConfig();
        auto *notifier = new QSocketNotifier(g_fd, QSocketNotifier::Read, &context);
        QObject::connect(notifier, &QSocketNotifier::activated, &context, [this] { readMessages(); });
    }

    // DecorationBridge::init and initPlugin: the configured plug-in, then Breeze, then Aurorae.
    void loadPlugin() {
        factory.reset();
        settings.reset();
        loadedPlugin.clear();
        if (config.noPlugin) return;
        settings = std::make_shared<KDecoration3::DecorationSettings>(bridge.get());
        if (!initPlugin(config.plugin) && config.plugin != s_defaultPlugin) initPlugin(s_defaultPlugin);
        if (!factory && config.plugin != s_fallbackPlugin) initPlugin(s_fallbackPlugin);
        if (!factory) settings.reset();
    }

    bool initPlugin(const QString &id) {
        const KPluginMetaData metaData = KPluginMetaData::findPluginById(s_pluginDirectory, id);
        if (!metaData.isValid()) {
            std::fprintf(stderr, "rainbow-decoration: no decoration plug-in %s\n", qPrintable(id));
            return false;
        }
        auto result = KPluginFactory::loadFactory(metaData);
        if (!result) {
            std::fprintf(stderr, "rainbow-decoration: %s: %s\n", qPrintable(id), qPrintable(result.errorText));
            return false;
        }
        factory.reset(result.plugin);
        loadedPlugin = id;
        // DecorationBridge::loadMetaData and findTheme.
        recommendedBorderSize.clear();
        defaultTheme.clear();
        themes = false;
        const QVariantMap map = metaData.rawData().value(s_pluginDirectory).toObject().toVariantMap();
        recommendedBorderSize = map.value(QStringLiteral("recommendedBorderSize")).toString();
        themes = map.value(QStringLiteral("themes")).toBool();
        defaultTheme = map.value(QStringLiteral("defaultTheme")).toString();
        return true;
    }

    QString theme() const {
        if (!themes) return QString();
        return config.theme.isEmpty() ? defaultTheme : config.theme;
    }

    void sendHello() {
        rdp_hello hello = {};
        hello.header = {RDP_HELLO, 0};
        hello.version = RDP_VERSION;
        hello.ready = factory ? 1 : 0;
        hello.double_click_msec = config.doubleClickMsec;
        hello.drag_distance = config.dragDistance;
        hello.titlebar_double_click = config.titlebarDoubleClick;
        sendPacket(&hello, sizeof(hello));
    }

    // --- Messages from carabiner ---------------------------------------------------------------------------------

    void readMessages() {
        for (;;) {
            alignas(rdp_pointer) unsigned char buffer[sizeof(rdp_text) + 64];
            const ssize_t got = recv(g_fd, buffer, sizeof(buffer), MSG_DONTWAIT);
            if (got < 0 && errno == EINTR) continue;
            if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
            if (got <= 0) fail("carabiner closed the connection");
            handle(buffer, static_cast<size_t>(got));
        }
    }

    template<typename T>
    static bool take(const unsigned char *data, size_t size, T &out) {
        if (size != sizeof(T)) return false;
        std::memcpy(&out, data, sizeof(T));
        return true;
    }

    void handle(const unsigned char *data, size_t size) {
        if (size < sizeof(rdp_header)) return;
        rdp_header header;
        std::memcpy(&header, data, sizeof(header));
        if (header.type == RDP_WINDOW_NEW) {
            if (size == sizeof(header) && header.window && !windows.count(header.window)) createWindow(header.window);
            return;
        }
        auto it = windows.find(header.window);
        if (it == windows.end()) return;
        Window *window = it->second.get();
        switch (header.type) {
        case RDP_WINDOW_STATE: {
            rdp_window_state state;
            if (take(data, size, state)) setState(window, state);
            break;
        }
        case RDP_WINDOW_TITLE:
        case RDP_WINDOW_APP_ID: {
            if (size > sizeof(rdp_text)) break;
            const QString text = QString::fromUtf8(reinterpret_cast<const char *>(data) + sizeof(header),
                static_cast<qsizetype>(size - sizeof(header)));
            if (header.type == RDP_WINDOW_TITLE) {
                setTitle(window, text);
            } else {
                setAppId(window, text);
            }
            break;
        }
        case RDP_WINDOW_DESTROY:
            if (size == sizeof(header)) destroyWindow(header.window);
            break;
        case RDP_POINTER: {
            rdp_pointer pointer;
            if (take(data, size, pointer)) handlePointer(window, pointer);
            break;
        }
        case RDP_FRAME_DONE: {
            rdp_frame_done done;
            if (take(data, size, done) && done.serial == window->serial) {
                window->inFlight = false;
                if (window->dirty) scheduleRender(window);
            }
            break;
        }
        default:
            break;
        }
    }

    // --- Windows -------------------------------------------------------------------------------------------------

    // DecorationBridge::createDecoration.
    void createDecoration(Window *window) {
        if (!factory || window->decoration) return;
        QVariantMap args({{QStringLiteral("bridge"),
            QVariant::fromValue(static_cast<KDecoration3::DecorationBridge *>(bridge.get()))}});
        const QString name = theme();
        if (!name.isEmpty()) args.insert(QStringLiteral("theme"), name);
        auto *decoration = factory->create<KDecoration3::Decoration>(window->holder.get(), QVariantList{args});
        if (!decoration) return;
        decoration->setSettings(settings);
        decoration->create();
        if (!decoration->init()) {
            std::fprintf(stderr, "rainbow-decoration: the decoration theme %s didn't start\n", qPrintable(name));
            delete decoration;
            return;
        }
        window->decoration = decoration;
        decoration->apply(decoration->nextState()->clone());
        QObject::connect(decoration, &KDecoration3::Decoration::nextStateChanged, &context,
            [decoration](std::shared_ptr<KDecoration3::DecorationState> state) { decoration->apply(state->clone()); });
        QObject::connect(decoration, &KDecoration3::Decoration::damaged, &context,
            [this, window] { scheduleRender(window); });
        QObject::connect(decoration, &KDecoration3::Decoration::bordersChanged, &context,
            [this, window] { bordersChanged(window); });
        QObject::connect(decoration, &KDecoration3::Decoration::resizeOnlyBordersChanged, &context,
            [this, window] { bordersChanged(window); });
        QObject::connect(decoration, &KDecoration3::Decoration::titleBarChanged, &context,
            [this, window] { bordersChanged(window); });
        QObject::connect(decoration, &KDecoration3::Decoration::shadowChanged, &context,
            [this, window](const std::shared_ptr<KDecoration3::DecorationShadow> &) { sendShadow(window); });
        QObject::connect(decoration, &KDecoration3::Decoration::sectionUnderMouseChanged, &context,
            [window](Qt::WindowFrameSection section) {
                rdp_section_message message = {};
                message.header = {RDP_SECTION, window->id};
                message.section = static_cast<uint32_t>(section);
                sendPacket(&message, sizeof(message));
            });
        bordersChanged(window);
        sendShadow(window);
    }

    void createWindow(uint32_t id) {
        auto window = std::make_unique<Window>();
        window->id = id;
        window->holder = std::make_unique<QObject>();
        window->state.width = window->state.height = 1;
        window->state.scale = RDP_SCALE_DENOMINATOR;
        window->icon = QIcon::fromTheme(QStringLiteral("wayland"));
        Window *raw = window.get();
        byHolder[raw->holder.get()] = raw;
        windows[id] = std::move(window);
        createDecoration(raw);
    }

    void destroyDecoration(Window *window) {
        if (!window->decoration) return;
        if (toolTipWindow == window->id) {
            // Carabiner takes the tooltip down with the frame.
            toolTipWakeUp.stop();
            toolTipShowing = false;
            toolTipWindow = 0;
        }
        QObject::disconnect(window->decoration, nullptr, &context, nullptr);
        delete window->decoration;
        window->decoration = nullptr;
        window->bordersSent = false;
        window->hovering = false;
    }

    void destroyWindow(uint32_t id) {
        auto it = windows.find(id);
        if (it == windows.end()) return;
        destroyDecoration(it->second.get());
        byHolder.erase(it->second->holder.get());
        windows.erase(it);
    }

    void setState(Window *window, rdp_window_state state) {
        state.width = std::max(state.width, 1);
        state.height = std::max(state.height, 1);
        if (state.scale < RDP_SCALE_DENOMINATOR / 4 || state.scale > RDP_SCALE_DENOMINATOR * 16) {
            state.scale = RDP_SCALE_DENOMINATOR;
        }
        const rdp_window_state old = window->state;
        window->state = state;
        if (!window->decoration) return;
        KDecoration3::DecoratedWindow *client = window->decoration->window();
        const uint32_t changed = old.flags ^ state.flags;
        if (changed & RDP_STATE_ACTIVE) Q_EMIT client->activeChanged(state.flags & RDP_STATE_ACTIVE);
        if (changed & (RDP_STATE_MAXIMIZED_HORIZONTALLY | RDP_STATE_MAXIMIZED_VERTICALLY)) {
            Q_EMIT client->maximizedHorizontallyChanged(client->isMaximizedHorizontally());
            Q_EMIT client->maximizedVerticallyChanged(client->isMaximizedVertically());
            Q_EMIT client->maximizedChanged(client->isMaximized());
        }
        if (changed & RDP_STATE_CLOSEABLE) Q_EMIT client->closeableChanged(client->isCloseable());
        if (changed & RDP_STATE_MAXIMIZABLE) Q_EMIT client->maximizeableChanged(client->isMaximizeable());
        if (changed & RDP_STATE_MINIMIZABLE) Q_EMIT client->minimizeableChanged(client->isMinimizeable());
        if (changed & RDP_STATE_MOVABLE) Q_EMIT client->moveableChanged(client->isMoveable());
        if (changed & RDP_STATE_RESIZABLE) Q_EMIT client->resizeableChanged(client->isResizeable());
        if (changed & RDP_STATE_KEEP_ABOVE) Q_EMIT client->keepAboveChanged(client->isKeepAbove());
        if (changed & RDP_STATE_KEEP_BELOW) Q_EMIT client->keepBelowChanged(client->isKeepBelow());
        if (changed & RDP_STATE_ON_ALL_DESKTOPS) Q_EMIT client->onAllDesktopsChanged(client->isOnAllDesktops());
        if (old.adjacent_edges != state.adjacent_edges) {
            Q_EMIT client->adjacentScreenEdgesChanged(client->adjacentScreenEdges());
        }
        if (old.width != state.width) Q_EMIT client->widthChanged(state.width);
        if (old.height != state.height) Q_EMIT client->heightChanged(state.height);
        if (old.width != state.width || old.height != state.height) Q_EMIT client->sizeChanged(client->size());
        if (old.scale != state.scale) {
            Q_EMIT client->scaleChanged();
            Q_EMIT client->nextScaleChanged();
        }
        scheduleRender(window);
    }

    void setTitle(Window *window, const QString &title) {
        if (window->title == title) return;
        window->title = title;
        if (window->decoration) Q_EMIT window->decoration->window()->captionChanged(title);
    }

    // The window's icon: its desktop file's Icon, as KWin finds it for Wayland windows, else "wayland".
    static QIcon iconFor(const QString &appId) {
        const QIcon fallback = QIcon::fromTheme(QStringLiteral("wayland"));
        const bool safe = !appId.isEmpty() && appId.size() <= 255 && !appId.startsWith(QLatin1Char('.'))
            && std::all_of(appId.begin(), appId.end(), [](QChar c) {
                   return c.isLetterOrNumber() || c == QLatin1Char('.') || c == QLatin1Char('-') || c == QLatin1Char('_');
               });
        if (!safe) return fallback;
        for (const QString &id : {appId, appId.toLower()}) {
            const QString path = QStandardPaths::locate(QStandardPaths::ApplicationsLocation, id + QStringLiteral(".desktop"));
            if (path.isEmpty()) continue;
            const QString name = KConfig(path, KConfig::SimpleConfig).group(QStringLiteral("Desktop Entry"))
                .readEntry("Icon", QString());
            if (name.isEmpty()) break;
            const QIcon icon = name.startsWith(QLatin1Char('/'))
                ? (QFileInfo::exists(name) ? QIcon(name) : QIcon()) : QIcon::fromTheme(name);
            if (!icon.isNull()) return icon;
            break;
        }
        const QIcon themed = QIcon::fromTheme(appId);
        return themed.isNull() ? fallback : themed;
    }

    void setAppId(Window *window, const QString &appId) {
        if (window->appId == appId) return;
        window->appId = appId;
        window->icon = iconFor(appId);
        if (window->decoration) Q_EMIT window->decoration->window()->iconChanged(window->icon);
    }

    // --- Tooltips ------------------------------------------------------------------------------------------------

    void requestShowToolTip(Window *window, const QString &text) {
        if (!config.showToolTips) return;  // kwinrc [org.kde.kdecoration2] ShowToolTips, as KWin checks
        toolTipWindow = window->id;
        toolTipText = text;
        toolTipWakeUp.start(toolTipFallAsleep.hasExpired() ? 700 : 20);
    }

    void requestHideToolTip() {
        toolTipWakeUp.stop();
        if (toolTipShowing) {
            rdp_tooltip message = {};
            message.header = {RDP_TOOLTIP, toolTipWindow};
            sendPacket(&message, sizeof(message));
        }
        toolTipShowing = false;
    }

    static QColor mix(const QColor &a, const QColor &b, qreal bias) {  // KColorUtils::mix
        if (!(bias > 0)) return a;
        if (bias >= 1) return b;
        const qreal alpha = a.alphaF() + (b.alphaF() - a.alphaF()) * bias;
        if (alpha <= 0) return Qt::transparent;
        auto channel = [&](qreal x, qreal y) {
            return std::clamp((x * a.alphaF() + (y * b.alphaF() - x * a.alphaF()) * bias) / alpha, 0.0, 1.0);
        };
        return QColor::fromRgbF(channel(a.redF(), b.redF()), channel(a.greenF(), b.greenF()),
            channel(a.blueF(), b.blueF()), alpha);
    }

    // A QToolTip as Breeze draws one: the tooltip colours of the colour scheme, Breeze's menu frame
    // (drawPanelTipLabelPrimitive: Frame_FrameRadius 5, a 1 px outline mixed by the frame contrast) and
    // QTipLabel's margin of 1 + PM_ToolTipLabelFrameWidth (3).
    QImage renderToolTip(const QString &text, qreal scale) const {
        KSharedConfig::Ptr globals = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
        const KColorScheme scheme(QPalette::Active, KColorScheme::Tooltip, globals);
        const QColor background = scheme.background().color();
        const QColor foreground = scheme.foreground().color();
        const QColor outline = mix(background, foreground, KColorScheme::frameContrast());
        const QString shown = text.left(1000);
        const qreal margin = 4;
        const QFontMetricsF metrics(config.toolTipFont);
        const QRectF textRect = metrics.boundingRect(QRectF(0, 0, 600, 4000), Qt::AlignLeft | Qt::TextWordWrap, shown);
        const QSizeF logical(std::ceil(textRect.width()) + 2 * margin, std::ceil(textRect.height()) + 2 * margin);
        const QSize pixels(ceilInt(logical.width() * scale), ceilInt(logical.height() * scale));
        if (pixels.isEmpty() || pixels.width() > int(RDP_MAX_TOOLTIP_SIDE) || pixels.height() > int(RDP_MAX_TOOLTIP_SIDE)) {
            return QImage();
        }
        QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setBrush(background);
        painter.setPen(outline);
        painter.drawRoundedRect(QRectF(QPointF(0, 0), logical).adjusted(0.5, 0.5, -0.5, -0.5), 4.5, 4.5);
        painter.setPen(foreground);
        painter.setFont(config.toolTipFont);
        painter.drawText(QRectF(margin, margin, std::ceil(textRect.width()), std::ceil(textRect.height())),
            Qt::AlignLeft | Qt::TextWordWrap, shown);
        painter.end();
        return image;
    }

    void showToolTipNow() {
        auto it = windows.find(toolTipWindow);
        if (it == windows.end() || !it->second->decoration || toolTipText.isEmpty()) return;
        const QImage image = renderToolTip(toolTipText, it->second->scale());
        if (image.isNull()) return;
        rdp_tooltip message = {};
        message.header = {RDP_TOOLTIP, toolTipWindow};
        message.present = 1;
        message.scale = it->second->state.scale ? it->second->state.scale : RDP_SCALE_DENOMINATOR;
        message.image_width = static_cast<uint32_t>(image.width());
        message.image_height = static_cast<uint32_t>(image.height());
        message.stride = message.image_width * 4u;
        const size_t bytes = size_t(message.stride) * message.image_height;
        const int fd = sealedMemfd(bytes);
        if (fd < 0) return;
        void *map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (map == MAP_FAILED) {
            close(fd);
            return;
        }
        for (int y = 0; y < image.height(); y++) {
            std::memcpy(static_cast<unsigned char *>(map) + size_t(y) * message.stride, image.constScanLine(y), message.stride);
        }
        munmap(map, bytes);
        sendPacket(&message, sizeof(message), fd);
        close(fd);
        toolTipShowing = true;
    }

    // --- Borders, shadow, drawing --------------------------------------------------------------------------------

    rdp_borders currentBorders(Window *window) const {
        rdp_borders b = {};
        b.header = {RDP_BORDERS, window->id};
        KDecoration3::Decoration *d = window->decoration;
        if (!d) return b;
        const QMarginsF borders = d->borders();
        b.left = clampBorder(borders.left());
        b.top = clampBorder(borders.top());
        b.right = clampBorder(borders.right());
        b.bottom = clampBorder(borders.bottom());
        const QMarginsF resize = d->resizeOnlyBorders();
        b.resize_left = clampBorder(resize.left());
        b.resize_top = clampBorder(resize.top());
        b.resize_right = clampBorder(resize.right());
        b.resize_bottom = clampBorder(resize.bottom());
        const QRect title = d->titleBar().toAlignedRect();
        b.titlebar = {title.x(), title.y(), title.width(), title.height()};
        return b;
    }

    void bordersChanged(Window *window) {
        const rdp_borders b = currentBorders(window);
        if (!window->bordersSent || std::memcmp(&b, &window->borders, sizeof(b)) != 0) {
            window->borders = b;
            window->bordersSent = true;
            sendPacket(&b, sizeof(b));
        }
        scheduleRender(window);
    }

    void sendShadow(Window *window) {
        rdp_shadow message = {};
        message.header = {RDP_SHADOW, window->id};
        const std::shared_ptr<KDecoration3::DecorationShadow> shadow = window->decoration ? window->decoration->shadow() : nullptr;
        QImage image = shadow ? shadow->shadow() : QImage();
        if (!shadow || image.isNull() || shadow->innerShadowRect().isNull()) {
            sendPacket(&message, sizeof(message));
            return;
        }
        // Follow the same shadow when the plug-in changes it in place.
        QObject::disconnect(shadow.get(), nullptr, &context, nullptr);
        QObject::connect(shadow.get(), &KDecoration3::DecorationShadow::shadowChanged, &context, [this, window] { sendShadow(window); });
        QObject::connect(shadow.get(), &KDecoration3::DecorationShadow::innerShadowRectChanged, &context, [this, window] { sendShadow(window); });
        QObject::connect(shadow.get(), &KDecoration3::DecorationShadow::paddingChanged, &context, [this, window] { sendShadow(window); });
        if (image.devicePixelRatio() != 1.0) {
            image = image.scaled(image.deviceIndependentSize().toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (image.width() > int(RDP_MAX_SHADOW_SIDE) || image.height() > int(RDP_MAX_SHADOW_SIDE)) {
            sendPacket(&message, sizeof(message));
            return;
        }
        const QRect inner = shadow->innerShadowRect().toAlignedRect().intersected(image.rect());
        const QMarginsF padding = shadow->padding();
        message.present = 1;
        message.image_width = static_cast<uint32_t>(image.width());
        message.image_height = static_cast<uint32_t>(image.height());
        message.stride = message.image_width * 4u;
        message.padding_left = clampBorder(padding.left());
        message.padding_top = clampBorder(padding.top());
        message.padding_right = clampBorder(padding.right());
        message.padding_bottom = clampBorder(padding.bottom());
        message.inner = {inner.x(), inner.y(), std::max(inner.width(), 1), std::max(inner.height(), 1)};
        const size_t bytes = size_t(message.stride) * message.image_height;
        const int fd = sealedMemfd(bytes);
        if (fd < 0) return;
        void *map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (map == MAP_FAILED) {
            close(fd);
            return;
        }
        for (int y = 0; y < image.height(); y++) {
            std::memcpy(static_cast<unsigned char *>(map) + size_t(y) * message.stride, image.constScanLine(y), message.stride);
        }
        munmap(map, bytes);
        sendPacket(&message, sizeof(message), fd);
        close(fd);
    }

    void scheduleRender(Window *window) {
        window->dirty = true;
        if (window->renderScheduled || window->inFlight) return;
        window->renderScheduled = true;
        const uint32_t id = window->id;
        QTimer::singleShot(0, &context, [this, id] {
            auto it = windows.find(id);
            if (it == windows.end()) return;
            it->second->renderScheduled = false;
            render(it->second.get());
        });
    }

    // DecorationRenderer: the four strips, each painted at the display scale, packed in one atlas
    // (top, then bottom, then left and right side by side).
    void render(Window *window) {
        if (!window->decoration || window->inFlight || !window->dirty || !window->bordersSent) return;
        window->dirty = false;
        const rdp_borders &b = window->borders;
        const qreal scale = window->scale();
        const int clientWidth = window->state.width, clientHeight = window->state.height;
        const int width = clientWidth + b.left + b.right, height = clientHeight + b.top + b.bottom;
        const QRect parts[4] = {
            QRect(0, 0, width, b.top),                           // top
            QRect(0, height - b.bottom, width, b.bottom),        // bottom
            QRect(0, b.top, b.left, clientHeight),               // left
            QRect(width - b.right, b.top, b.right, clientHeight),  // right
        };
        QSize pixelSizes[4];
        for (int i = 0; i < 4; i++) {
            pixelSizes[i] = parts[i].isEmpty() ? QSize(0, 0)
                : QSize(ceilInt(parts[i].width() * scale), ceilInt(parts[i].height() * scale));
        }
        const int atlasWidth = std::max({pixelSizes[0].width(), pixelSizes[1].width(),
            pixelSizes[2].width() + pixelSizes[3].width(), 1});
        const int sideHeight = std::max(pixelSizes[2].height(), pixelSizes[3].height());
        const int atlasHeight = std::max(pixelSizes[0].height() + pixelSizes[1].height() + sideHeight, 1);
        if (atlasWidth > int(RDP_MAX_ATLAS_SIDE) || atlasHeight > int(RDP_MAX_ATLAS_SIDE)) return;
        const QPoint origins[4] = {
            QPoint(0, 0),
            QPoint(0, pixelSizes[0].height()),
            QPoint(0, pixelSizes[0].height() + pixelSizes[1].height()),
            QPoint(pixelSizes[2].width(), pixelSizes[0].height() + pixelSizes[1].height()),
        };
        const size_t stride = size_t(atlasWidth) * 4u;
        const size_t bytes = stride * size_t(atlasHeight);
        if (window->memfd < 0 || window->memfdSize < bytes) {
            if (window->memfd >= 0) close(window->memfd);
            window->memfd = sealedMemfd(bytes);
            window->memfdSize = window->memfd >= 0 ? bytes : 0;
            if (window->memfd < 0) return;
        }
        void *map = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, window->memfd, 0);
        if (map == MAP_FAILED) return;
        QImage atlas(static_cast<uchar *>(map), atlasWidth, atlasHeight, static_cast<qsizetype>(stride),
            QImage::Format_ARGB32_Premultiplied);
        atlas.fill(Qt::transparent);
        for (int i = 0; i < 4; i++) {
            if (pixelSizes[i].isEmpty()) continue;
            QImage part(pixelSizes[i], QImage::Format_ARGB32_Premultiplied);
            part.setDevicePixelRatio(scale);
            part.fill(Qt::transparent);
            QPainter painter(&part);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.translate(-QPointF(parts[i].topLeft()));
            painter.setClipRect(parts[i]);
            window->decoration->paint(&painter, QRectF(parts[i]));
            painter.end();
            QPainter copy(&atlas);
            copy.setCompositionMode(QPainter::CompositionMode_Source);
            part.setDevicePixelRatio(1.0);
            copy.drawImage(origins[i], part);
        }
        munmap(map, bytes);
        rdp_frame frame = {};
        frame.header = {RDP_FRAME, window->id};
        frame.serial = ++window->serial;
        frame.scale = window->state.scale;
        frame.width = width;
        frame.height = height;
        frame.left = b.left;
        frame.top = b.top;
        frame.right = b.right;
        frame.bottom = b.bottom;
        frame.atlas_width = static_cast<uint32_t>(atlasWidth);
        frame.atlas_height = static_cast<uint32_t>(atlasHeight);
        frame.stride = static_cast<uint32_t>(stride);
        rdp_rect *rects[4] = {&frame.top_rect, &frame.bottom_rect, &frame.left_rect, &frame.right_rect};
        for (int i = 0; i < 4; i++) {
            *rects[i] = {origins[i].x(), origins[i].y(), pixelSizes[i].width(), pixelSizes[i].height()};
        }
        window->inFlight = true;
        sendPacket(&frame, sizeof(frame), window->memfd);
    }

    // --- Input, as DecorationEventFilter --------------------------------------------------------------------------

    static Qt::KeyboardModifiers modifiers(uint32_t bits) {
        Qt::KeyboardModifiers m;
        if (bits & RDP_MODIFIER_SHIFT) m |= Qt::ShiftModifier;
        if (bits & RDP_MODIFIER_CONTROL) m |= Qt::ControlModifier;
        if (bits & RDP_MODIFIER_ALT) m |= Qt::AltModifier;
        if (bits & RDP_MODIFIER_META) m |= Qt::MetaModifier;
        return m;
    }

    void handlePointer(Window *window, const rdp_pointer &pointer) {
        KDecoration3::Decoration *decoration = window->decoration;
        if (!decoration) {
            if (pointer.kind == RDP_POINTER_PRESS) {
                rdp_press_result result = {};
                result.header = {RDP_PRESS_RESULT, window->id};
                result.button = pointer.button;
                sendPacket(&result, sizeof(result));
            }
            return;
        }
        const QPointF position(pointer.x, pointer.y);
        const Qt::MouseButtons buttons = Qt::MouseButtons::fromInt(int(pointer.buttons & 0x1f));
        switch (pointer.kind) {
        case RDP_POINTER_MOTION: {
            if (!window->hovering) {
                window->hovering = true;
                QHoverEvent enter(QEvent::HoverEnter, position, position, QPointF(-1, -1));
                QCoreApplication::sendEvent(decoration, &enter);
            }
            QHoverEvent move(QEvent::HoverMove, position, position, position);
            QCoreApplication::sendEvent(decoration, &move);
            break;
        }
        case RDP_POINTER_LEAVE: {
            window->hovering = false;
            QHoverEvent leave(QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), QPointF(-1, -1));
            QCoreApplication::sendEvent(decoration, &leave);
            break;
        }
        case RDP_POINTER_PRESS:
        case RDP_POINTER_RELEASE: {
            const bool press = pointer.kind == RDP_POINTER_PRESS;
            QMouseEvent event(press ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease, position, position,
                static_cast<Qt::MouseButton>(pointer.button & 0x1f), buttons, modifiers(pointer.modifiers));
            event.setTimestamp(pointer.time_msec);
            event.setAccepted(false);
            QCoreApplication::sendEvent(decoration, &event);
            if (press) {
                rdp_press_result result = {};
                result.header = {RDP_PRESS_RESULT, window->id};
                result.button = pointer.button;
                result.accepted = event.isAccepted() ? 1 : 0;
                result.section = static_cast<uint32_t>(decoration->sectionUnderMouse());
                sendPacket(&result, sizeof(result));
            }
            break;
        }
        case RDP_POINTER_AXIS: {
            const QPoint angle = pointer.axis_horizontal ? QPoint(pointer.axis_delta, 0) : QPoint(0, pointer.axis_delta);
            QWheelEvent event(position, position, QPoint(), angle, buttons, modifiers(pointer.modifiers),
                Qt::NoScrollPhase, false);
            event.setAccepted(false);
            QCoreApplication::sendEvent(decoration, &event);
            break;
        }
        default:
            break;
        }
    }

    // --- Settings changes ---------------------------------------------------------------------------------------

    void watchConfig() {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        if (!dir.isEmpty()) watcher.addPath(dir);
        rewatchFiles();
        reloadTimer.setSingleShot(true);
        reloadTimer.setInterval(250);
        QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &context, [this] { reloadTimer.start(); });
        QObject::connect(&watcher, &QFileSystemWatcher::fileChanged, &context, [this] { reloadTimer.start(); });
        QObject::connect(&reloadTimer, &QTimer::timeout, &context, [this] { reload(); });
    }

    // Only the files that change how decorations look; the directory sees every app's settings.
    QStringList watchedFiles() const {
        QStringList files;
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        for (const char *name : {"kwinrc", "kdeglobals", "breezerc", "auroraerc"}) {
            files << dir + QLatin1Char('/') + QLatin1String(name);
        }
        return files;
    }

    void rewatchFiles() {
        for (const QString &file : watchedFiles()) {
            if (QFileInfo::exists(file) && !watcher.files().contains(file)) watcher.addPath(file);
        }
    }

    bool stampsChanged() {
        bool changed = false;
        for (const QString &file : watchedFiles()) {
            const QFileInfo info(file);
            const QDateTime stamp = info.exists() ? info.lastModified() : QDateTime();
            auto it = stamps.find(file);
            if (it == stamps.end() || it->second != stamp) {
                changed = changed || it != stamps.end();
                stamps[file] = stamp;
            }
        }
        return changed;
    }

    void reload() {
        rewatchFiles();
        if (!stampsChanged()) return;
        const Config before = config;
        config = readConfig();
        palette.update();
        QIcon::setThemeName(config.iconTheme);
        const bool pluginChanged = before.noPlugin != config.noPlugin || before.plugin != config.plugin
            || before.theme != config.theme;
        const bool helloChanged = before.doubleClickMsec != config.doubleClickMsec
            || before.dragDistance != config.dragDistance || before.titlebarDoubleClick != config.titlebarDoubleClick;
        if (pluginChanged) {
            // DecorationBridge::reconfigure: a new plug-in or theme means new decorations for every window.
            const bool wasReady = factory != nullptr;
            for (auto &entry : windows) destroyDecoration(entry.second.get());
            loadPlugin();
            for (auto &entry : windows) createDecoration(entry.second.get());
            if (wasReady != (factory != nullptr) || helloChanged) sendHello();
        } else {
            if (helloChanged) sendHello();
            if (settings) {
                Q_EMIT settings->decorationButtonsLeftChanged(config.left);
                Q_EMIT settings->decorationButtonsRightChanged(config.right);
                Q_EMIT settings->closeOnDoubleClickOnMenuChanged(config.closeOnDoubleClickOnMenu);
                Q_EMIT settings->borderSizeChanged(settings->borderSize());
                Q_EMIT settings->fontChanged(config.font);
                Q_EMIT settings->reconfigured();
            }
        }
        for (auto &entry : windows) {
            Window *window = entry.second.get();
            window->icon = iconFor(window->appId);
            if (window->decoration) {
                Q_EMIT window->decoration->window()->paletteChanged(palette.palette());
                Q_EMIT window->decoration->window()->iconChanged(window->icon);
                window->decoration->update();
            }
            scheduleRender(window);
        }
    }
};

void WindowImpl::requestShowToolTip(const QString &text) {
    g_helper->requestShowToolTip(m_window, text);
}

void WindowImpl::requestHideToolTip() {
    g_helper->requestHideToolTip();
}

QPalette WindowImpl::palette() const {
    return g_helper->palette.palette();
}

QColor WindowImpl::color(KDecoration3::ColorGroup group, KDecoration3::ColorRole role) const {
    return g_helper->palette.color(group, role);
}

SettingsImpl::SettingsImpl(KDecoration3::DecorationSettings *parent)
    : KDecoration3::DecorationSettingsPrivate(parent) {}

bool SettingsImpl::isCloseOnDoubleClickOnMenu() const {
    return g_helper->config.closeOnDoubleClickOnMenu;
}

QList<KDecoration3::DecorationButtonType> SettingsImpl::decorationButtonsLeft() const {
    return g_helper->config.left;
}

QList<KDecoration3::DecorationButtonType> SettingsImpl::decorationButtonsRight() const {
    return g_helper->config.right;
}

KDecoration3::BorderSize SettingsImpl::borderSize() const {
    // BorderSizeAuto: the plug-in's recommendation, falling back to Normal (SettingsImpl::readSettings).
    if (g_helper->config.borderSizeAuto) return borderSizeFromString(g_helper->recommendedBorderSize);
    return borderSizeFromString(g_helper->config.borderSize);
}

QFont SettingsImpl::font() const {
    return g_helper->config.font;
}

std::unique_ptr<KDecoration3::DecoratedWindowPrivate> Bridge::createClient(KDecoration3::DecoratedWindow *client,
        KDecoration3::Decoration *decoration) {
    auto it = g_helper->byHolder.find(decoration->parent());
    if (it == g_helper->byHolder.end()) fail("a decoration was made for no window");
    return std::make_unique<WindowImpl>(it->second, client, decoration);
}

}  // namespace

int main(int argc, char **argv) {
    for (int i = 1; i + 1 < argc; i++) {
        if (std::strcmp(argv[i], "--fd") == 0) g_fd = std::atoi(argv[i + 1]);
    }
    if (g_fd < 0) {
        std::fprintf(stderr, "usage: rainbow-decoration --fd N\n");
        return 2;
    }
    fcntl(g_fd, F_SETFD, FD_CLOEXEC);
    // Nothing is shown by this process itself; Aurorae's QML themes draw with Qt Quick's software renderer.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("rainbow-decoration"));
    QGuiApplication::setQuitOnLastWindowClosed(false);
    Helper helper;
    g_helper = &helper;
    helper.start();
    const int status = app.exec();
    g_helper = nullptr;
    return status;
}
