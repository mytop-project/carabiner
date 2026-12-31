# Dismissing a notification (tracker #1017): on Mech's laptop it ends the Lavender session and returns to the login
# screen. Each way a popup goes away is tried on its own notification, and after each the compositor and the shell
# must still be the same processes: closed by the app over D-Bus, the popup's close button clicked with the
# pointer, its body clicked (the default action), the close button tapped on a touchscreen, and the popup's own
# timeout. Where the popup is comes from the WAYLAND_DEBUG=server trace (Lavender only; the clicks are "not run"
# without it).
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;
use Time::HiRes 'sleep';

my $count = 0;

sub pids () {
    root_console();
    my $comp = compositor_name();
    my $out = script_output("echo \$(pgrep -u tester -x $comp | head -1) \$(pgrep -u tester -x plasmashell | head -1); true",
        proceed_on_failure => 1);
    my ($c, $s) = split ' ', $out;
    return ($c // '', $s // '');
}

# Show a notification as the user; returns its id ('' when the server gave none).
sub notify ($summary, $timeout = 0) {
    $count++;
    my $unit = "notify-$count";
    user_run($unit, "gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications"
          . " --method org.freedesktop.Notifications.Notify oqa 0 dialog-information '$summary' 'openQA dismissal check'"
          . " \"['default', 'Open']\" '{}' $timeout");
    sleep 4;
    my $id = script_output("journalctl -b -o cat --no-pager _SYSTEMD_USER_UNIT=oqa-$unit.service | sed -n 's/^(uint32 \\([0-9]*\\),)\$/\\1/p' | tail -1; true",
        proceed_on_failure => 1);
    $id =~ s/\s+//g;
    return $id;
}

sub place () {
    root_console();
    my $out = script_output('oqa-input notification-place; true', proceed_on_failure => 1);
    return $out =~ /^(-?\d+) (-?\d+) (\d+) (\d+)$/m ? ($1, $2, $3, $4) : ();
}

sub run ($self) {
    my @ways = ('closed over D-Bus', 'close button clicked', 'body clicked', 'close button tapped', 'timed out');
    unless (session_alive()) {
        record_row("dismiss a notification: $_", 'not run', 'the desktop session is not running') for @ways;
        return;
    }
    root_console();
    script_run 'modprobe uinput';
    my ($screen_w, $screen_h) = (1024, 768);
    my $mode = script_output('cat /sys/class/drm/card*-*/modes 2>/dev/null | head -1; true', proceed_on_failure => 1);
    ($screen_w, $screen_h) = ($1, $2) if $mode =~ /^(\d+)x(\d+)/m;
    for my $way (@ways) {
        my ($comp, $shell) = pids();
        unless ($comp && $shell) {
            record_row("dismiss a notification: $way", 'not run', 'the desktop session is not running');
            next;
        }
        desktop_console();
        mouse_set(5, 5);
        my $id = notify("OQA $way", $way eq 'timed out' ? 3000 : 0);
        my $detail = "notification $id";
        if ($way eq 'closed over D-Bus') {
            user_run("close-$count", "gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications"
                  . " --method org.freedesktop.Notifications.CloseNotification $id");
        } elsif ($way eq 'timed out') {
            sleep 6;
        } else {
            my ($x, $y, $w, $h) = place();
            unless (defined $h && $w > 0) {
                record_row("dismiss a notification: $way", 'not run', 'no popup position (no protocol trace in this session)');
                user_run("close-$count", "gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications"
                      . " --method org.freedesktop.Notifications.CloseNotification $id") if $id;
                sleep 3;
                next;
            }
            my ($px, $py) = $way eq 'body clicked' ? ($x + 60, $y + int($h / 2)) : ($x + $w - 20, $y + 20);
            $detail .= " at $x,$y ${w}x$h, pressed $px,$py";
            if ($way eq 'close button tapped') {
                root_console();
                script_run("oqa-input touch-tap $px $py $screen_w $screen_h", timeout => 60);
            } else {
                desktop_console();
                mouse_set($px, $py);
                sleep 1;
                save_screenshot;
                mouse_click;
            }
        }
        sleep 8;
        desktop_console();
        save_screenshot;
        my ($comp2, $shell2) = pids();
        my $kept = $comp2 eq $comp && $shell2 eq $shell;
        record_row("dismiss a notification: $way", $kept ? 'pass' : 'fail',
            "$detail; compositor $comp -> " . ($comp2 || 'gone') . ", shell $shell -> " . ($shell2 || 'gone'));
        unless ($kept) {
            script_run 'journalctl -b -o short-monotonic --no-pager _UID=$(id -u tester) | tail -n 80 > /var/tmp/oqa/notification-dismiss-journal.txt';
            last;
        }
    }
}

1;
