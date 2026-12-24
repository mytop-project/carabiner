# Open every System Settings module the install provides, in the desktop's own Settings app (systemsettings on
# KDE, lavender-settings on Lavender), one at a time: screenshot it, record whether the app is still running
# after a few seconds, keep its log. The summary compares the two desktops page by page.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub run ($self) {
    unless (session_alive()) {
        record_row('settings walk', 'not run', 'the desktop session is not running');
        return;
    }
    root_console();
    my $list = script_output(q{QT_QPA_PLATFORM=offscreen kcmshell6 --list 2>/dev/null | awk '/ - /{print $1}' | grep -E '^[A-Za-z0-9_.-]+$' | sort -u}, timeout => 120);
    my @kcms = grep { length } split /\s+/, $list;
    my $limit = get_var('SETTINGS_LIMIT', 0);
    splice(@kcms, $limit) if $limit && @kcms > $limit;
    record_info('modules', scalar(@kcms) . " Settings modules: @kcms");
    my $bin = settings_binary();
    my $sid = session_id();
    my $vt = script_output("loginctl show-session $sid -p VTNr --value; true", proceed_on_failure => 1);
    $vt =~ s/\s+//g;
    $vt = 1 unless $vt =~ /^[1-6]$/;
    select_console "tty$vt";
    # Nothing left open from earlier tests (a launcher popup would cover every window and make the baseline
    # match each page): Escape twice, then wait for popups to close.
    send_key 'esc';
    sleep 1;
    send_key 'esc';
    sleep 3;
    save_screenshot;
    record_info('baseline', 'desktop before the walk');
    my $n = 0;
    for my $kcm (@kcms) {
        $n++;
        root_console();
        script_run("oqa-user-run set$n $bin $kcm", timeout => 60);
        sleep 7;
        select_console "tty$vt";
        save_screenshot;
        record_info("kcm:$kcm", "$bin $kcm");
        root_console();
        my $alive = script_run("systemctl --user -M tester@ is-active -q oqa-set$n.service") == 0;
        script_run("journalctl _UID=1000 _SYSTEMD_USER_UNIT=oqa-set$n.service -o cat --no-pager > /var/tmp/oqa/settings/$kcm.log 2>&1");
        script_run("systemctl --user -M tester@ stop oqa-set$n.service 2>/dev/null; systemctl --user -M tester@ reset-failed oqa-set$n.service 2>/dev/null; true", timeout => 60);
        record_row("settings:$kcm", $alive ? 'running' : 'exited', '');
    }
}

sub test_flags ($self) { {fatal => 0} }

1;
