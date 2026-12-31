// oqa-slider.qml: a full-screen stock Qt Quick Controls slider for openQA's drag checks (tracker #1017).
// Every press, release, move and activation change is logged with "OQA " in front, so the check reads what
// the app itself received; as warnings, because KDE's qtlogging.ini drops debug messages such as console.log.
// The track runs from x = 50 to x = width - 50 in the middle of the screen.
import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: root
    visible: true
    visibility: Window.FullScreen
    title: "oqa-slider"
    onActiveChanged: console.warn("OQA active=" + active)

    Slider {
        id: slider
        x: 50
        width: root.width - 100
        anchors.verticalCenter: parent.verticalCenter
        from: 0
        to: 100
        value: 0
        onPressedChanged: console.warn("OQA pressed=" + pressed + " value=" + value.toFixed(1))
        onMoved: console.warn("OQA moved value=" + value.toFixed(1))
    }

    Timer {
        // The size is only final once the window is full screen.
        interval: 1500
        running: true
        onTriggered: console.warn("OQA ready " + root.width + "x" + root.height + " dpr=" + Screen.devicePixelRatio
            + " track=" + slider.x + "+" + slider.width + " y=" + Math.round(slider.y + slider.height / 2))
    }
}
