# Real login into the desktop under test through the display manager (Plasma Login): logind session, DRM,
# the user's service manager and login bus, the way the X13 starts it. The greeter is skipped with Plasma
# Login's own autologin setting, so the run needs no screen matching.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub run ($self) {
    root_console();
    my $session = desktop() eq 'kde' ? 'plasma' : 'mytop-native-lavender';
    assert_script_run 'ls /usr/share/wayland-sessions/';
    assert_script_run "test -f /usr/share/wayland-sessions/$session.desktop";
    assert_script_run "mkdir -p /etc/plasmalogin.conf.d && printf '[Autologin]\\nUser=tester\\nSession=$session.desktop\\n' > /etc/plasmalogin.conf.d/zz-openqa-autologin.conf";
    assert_script_run 'systemctl restart display-manager.service', timeout => 120;
    my $comp = compositor_name();
    my $up = script_run("( for i in \$(seq 180); do pgrep -u tester -x $comp >/dev/null && pgrep -u tester -x plasmashell >/dev/null && exit 0; sleep 1; done; exit 1 )", timeout => 240);
    if ($up != 0) {
        script_run 'ps -u tester -o pid,comm,args --no-headers | cut -c1-200';
        record_row('login', 'fail', "$comp or plasmashell not running 180 s after the display manager restart");
        die "$comp or plasmashell did not start\n";
    }
    # Let the session finish its autostart before anything is measured.
    sleep 40;
    my $sid = session_id();
    script_run "loginctl show-session $sid | tee /var/tmp/oqa/session.txt";
    my $type = script_output("loginctl show-session $sid -p Type --value; true", proceed_on_failure => 1);
    $type =~ s/\s+//g;
    desktop_console();
    save_screenshot;
    record_info('desktop', "Session $sid of type $type, compositor $comp");
    record_row('login', 'pass', "session $sid, type $type, $comp and plasmashell running");
}

sub test_flags ($self) { {fatal => 1} }

sub post_fail_hook ($self) {
    select_console 'root-virtio-terminal';
    script_run 'journalctl -b -o short-monotonic --no-pager > /var/tmp/oqa/journal.txt';
    upload_logs '/var/tmp/oqa/journal.txt', failok => 1;
    upload_logs '/var/tmp/oqa/results.tsv', failok => 1;
}

1;
