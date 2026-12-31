# An ordinary app crashing must leave the compositor and the shell running (#995).
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub pid_of ($name) {
    my $p = script_output("pgrep -u tester -x $name | head -1; true", proceed_on_failure => 1);
    $p =~ s/\s+//g;
    return $p;
}

sub run ($self) {
    unless (session_alive()) {
        record_row('app crash leaves the session', 'not run', 'the desktop session is not running');
        return;
    }
    root_console();
    my $comp = compositor_name();
    my ($c1, $s1) = (pid_of($comp), pid_of(q{'lavender-shell|plasmashell'}));
    user_run('crash', 'dolphin');
    my $started = script_run('( for i in $(seq 30); do pgrep -u tester -x dolphin >/dev/null && exit 0; sleep 1; done; exit 1 )', timeout => 60);
    if ($started != 0) {
        record_row('app crash leaves the session', 'fail', 'dolphin did not start');
        return;
    }
    sleep 5;
    desktop_console();
    save_screenshot;
    root_console();
    script_run 'pkill -SEGV -u tester -x dolphin';
    sleep 15;
    my ($c2, $s2) = (pid_of($comp), pid_of(q{'lavender-shell|plasmashell'}));
    desktop_console();
    save_screenshot;
    my $ok = $c1 && $c1 eq $c2 && $s1 && $s1 eq $s2;
    record_row('app crash leaves the session', $ok ? 'pass' : 'fail', "compositor $c1 -> $c2, shell $s1 -> $s2");
}

sub test_flags ($self) { {fatal => 0} }

1;
