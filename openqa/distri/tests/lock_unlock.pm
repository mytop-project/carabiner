# Lock through logind (what Meta+L and idle locking end up asking for), check logind's LockedHint, unlock by
# typing the password, check the session comes back.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub hint ($sid) {
    my $h = script_output("loginctl show-session $sid -p LockedHint --value; true", proceed_on_failure => 1);
    $h =~ s/\s+//g;
    return $h;
}

sub run ($self) {
    unless (session_alive()) {
        record_row('lock sets LockedHint', 'not run', 'the desktop session is not running');
        return;
    }
    my $sid = session_id();
    script_run "loginctl lock-session $sid";
    sleep 10;
    my $locked = hint($sid);
    desktop_console();
    save_screenshot;
    record_info('locked', "LockedHint=$locked");
    record_row('lock sets LockedHint', $locked eq 'yes' ? 'pass' : 'fail', "LockedHint=$locked");
    # record_row went back to the root console; type on the screen again.
    desktop_console();
    mouse_set(400, 300);
    sleep 2;
    type_password;
    send_key 'ret';
    sleep 10;
    save_screenshot;
    root_console();
    my $after = hint($sid);
    my $comp = compositor_name();
    my $alive = script_run("pgrep -u tester -x $comp >/dev/null && pgrep -u tester -x 'lavender-shell|plasmashell' >/dev/null") == 0;
    record_row('unlock by password', ($after eq 'no' && $alive) ? 'pass' : 'fail', "LockedHint=$after, session " . ($alive ? 'running' : 'gone'));
}

sub test_flags ($self) { {fatal => 0} }

1;
