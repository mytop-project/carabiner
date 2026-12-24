# Launch feedback (tracker #1017, K1): open the app launcher from the keyboard (Alt+F1, Plasma's default), type an
# app's name, press Enter, and screenshot the screen while the app starts. KDE draws the app's icon bouncing next
# to the pointer and a "starting" entry in the task manager; the report compares the area by the pointer.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;
use Time::HiRes 'sleep';

sub run ($self) {
    unless (session_alive()) {
        record_row('launcher starts an app from the keyboard', 'not run', 'the desktop session is not running');
        return;
    }
    root_console();
    script_run 'pkill -u tester -x dolphin; sleep 2';
    my $sid = session_id();
    my $vt = script_output("loginctl show-session $sid -p VTNr --value; true", proceed_on_failure => 1);
    $vt =~ s/\s+//g;
    $vt = 1 unless $vt =~ /^[1-6]$/;
    select_console "tty$vt";
    mouse_set(400, 300);
    sleep 2;
    save_screenshot;
    record_info('pointer:before', 'pointer at 400,300, nothing starting');
    send_key 'alt-f1';
    sleep 3;
    save_screenshot;
    record_info('launcher', 'after Alt+F1');
    type_string 'dolphin', max_interval => 30;
    sleep 3;
    save_screenshot;
    record_info('search', 'typed dolphin');
    send_key 'ret';
    for my $i (1 .. 6) {
        sleep 0.35;
        save_screenshot;
        record_info("pointer:launching-$i", 'while the app starts');
    }
    sleep 8;
    save_screenshot;
    record_info('pointer:after', 'the app should be open');
    root_console();
    my $started = script_run('( for i in $(seq 20); do pgrep -u tester -x dolphin >/dev/null && exit 0; sleep 1; done; exit 1 )', timeout => 40) == 0;
    record_row('launcher starts an app from the keyboard', $started ? 'pass' : 'fail', 'Alt+F1, type dolphin, Enter');
    script_run 'pkill -u tester -x dolphin';
    # Close a launcher left open (the first Escape clears its search field).
    select_console "tty$vt";
    send_key 'esc';
    sleep 1;
    send_key 'esc';

    # The same with an app that never opens a window (oqa-slow-start.desktop, written at image build): what
    # changes by the pointer is the startup feedback alone, until its timeout (5 s by default).
    root_console();
    my $have_probe = script_run('test -f /usr/share/applications/oqa-slow-start.desktop') == 0;
    return unless $have_probe;
    select_console "tty$vt";
    mouse_set(400, 300);
    sleep 2;
    save_screenshot;
    record_info('pointer:probe-before', 'nothing starting');
    send_key 'alt-f1';
    sleep 3;
    type_string 'Oqaprobe', max_interval => 30;
    sleep 3;
    save_screenshot;
    record_info('probe-search', 'typed Oqaprobe');
    send_key 'ret';
    for my $i (1 .. 8) {
        sleep 0.4;
        save_screenshot;
        record_info("pointer:probe-$i", 'probe starting, no window');
    }
    sleep 6;
    save_screenshot;
    record_info('pointer:probe-after-timeout', 'feedback should be gone');
    root_console();
    my $probe = script_run('pgrep -u tester -f "sleep 31" >/dev/null') == 0;
    record_row('launcher starts the windowless probe app', $probe ? 'pass' : 'fail', 'Alt+F1, type Oqaprobe, Enter; sleep 31 running afterwards');
    script_run 'pkill -u tester -f "^sleep 31$"';
    select_console "tty$vt";
    # The launcher's search field takes the first Escape; the second closes it.
    send_key 'esc';
    sleep 1;
    send_key 'esc';
}

sub test_flags ($self) { {fatal => 0} }

1;
