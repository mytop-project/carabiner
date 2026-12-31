# Is the logged-in session healthy: compositor, shell, the user's login bus, the desktop portal and the
# graphical session target (the #1006 failures), and no crashes so far.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub check ($name, $cmd, $detail) {
    my $rc = script_run("( $cmd )", timeout => 60);
    record_row($name, $rc == 0 ? 'pass' : 'fail', $detail);
}

sub run ($self) {
    root_console();
    my $comp = compositor_name();
    check('compositor running', "pgrep -u tester -x $comp", $comp);
    check('shell running', q{pgrep -u tester -x 'lavender-shell|plasmashell'}, 'lavender-shell');
    check('login bus up', 'busctl --user -M tester@ list --no-legend >/dev/null', 'busctl on the user bus');
    check('desktop portal active', 'systemctl --user -M tester@ is-active -q xdg-desktop-portal.service', 'xdg-desktop-portal.service');
    check('graphical-session.target active', 'systemctl --user -M tester@ is-active -q graphical-session.target', '');
    my $cores = script_output('coredumpctl list --no-legend 2>/dev/null | wc -l', proceed_on_failure => 1);
    $cores =~ s/\s+//g;
    record_row('no crashes since boot', $cores eq '0' ? 'pass' : 'fail', "$cores core dumps");
    script_run 'coredumpctl list --no-legend > /var/tmp/oqa/coredumps.txt 2>&1';
    # The first lines of each crash's backtrace, for the report.
    script_run q{for p in $(coredumpctl list --no-legend 2>/dev/null | awk '{print $5}'); do coredumpctl info "$p" 2>/dev/null | sed -n '1,/^$/p;/Stack trace/,+25p' | head -60; echo ----; done > /var/tmp/oqa/coredump-info.txt}, timeout => 120;
    # What each crashed program printed before it died (its own journal lines, not the core dump report).
    script_run q{for p in $(coredumpctl list --no-legend 2>/dev/null | awk '{print $5}'); do echo "== $p"; journalctl -b -o short-monotonic --no-pager _PID=$p 2>/dev/null | tail -n 40; done >> /var/tmp/oqa/coredump-info.txt}, timeout => 60;
    my $fds = script_output(q{journalctl -b --no-pager | grep -c 'Too many open files' || true}, proceed_on_failure => 1);
    $fds =~ s/\s+//g;
    record_row('bus broker never ran out of descriptors', $fds eq '0' ? 'pass' : 'fail', "$fds 'Too many open files' lines");
    script_run 'ps -u tester -o pid,comm,args --no-headers | cut -c1-300 > /var/tmp/oqa/processes.txt';
    script_run q{journalctl -b -o short-monotonic --no-pager _UID=$(id -u tester) | grep -iE 'segfault|dumped core|abort|fatal|crash|exited, code|Failed to start|Main process exited' | tail -n 80 > /var/tmp/oqa/session-errors.txt}, timeout => 60;
    script_run q{journalctl -b -o short-monotonic --no-pager | grep -iE 'mytop|carabiner|lavender|plasmalogin' | tail -n 120 > /var/tmp/oqa/session-journal-tail.txt}, timeout => 60;
    # The desktop's own session logs: Lavender's (under its XDG_STATE_HOME) and Plasma Login's.
    script_run 'oqa-session-logs /var/tmp/oqa', timeout => 60;
}

sub test_flags ($self) { {fatal => 0} }

1;
