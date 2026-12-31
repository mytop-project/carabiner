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

sub pids () {
    root_console();
    my $comp = compositor_name();
    my $out = script_output("echo \$(pgrep -u tester -x $comp | head -1) \$(pgrep -u tester -x 'lavender-shell|plasmashell' | head -1); true",
        proceed_on_failure => 1);
    my ($c, $s) = split ' ', $out;
    return ($c // '', $s // '');
}

# Show a notification as the user; returns its id ('' when the server gave none).
sub notify ($summary, $timeout = 0) {
    root_console();
    my $out = script_output("oqa-input notify '$summary' $timeout; true", proceed_on_failure => 1);
    sleep 4;
    return $out =~ /^(\d+)$/m ? $1 : '';
}

sub close_notification ($id) {
    root_console();
    script_run("oqa-input close-notification $id") if $id;
}

# The popup's place and size, or the helper's reason in the fifth element when it has none.
sub place () {
    root_console();
    my $out = script_output('oqa-input notification-place; true', proceed_on_failure => 1);
    return $out =~ /^(-?\d+) (-?\d+) (\d+) (\d+)$/m ? ($1, $2, $3, $4) : (undef, undef, undef, undef, $out);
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
        unless ($id) {
            record_row("dismiss a notification: $way", 'not run', 'the notification server gave no id');
            next;
        }
        my $detail = "notification $id";
        if ($way eq 'closed over D-Bus') {
            close_notification($id);
        } elsif ($way eq 'timed out') {
            sleep 6;
        } else {
            my ($x, $y, $w, $h, $why) = place();
            unless (defined $h && $w > 0) {
                record_row("dismiss a notification: $way", 'not run', 'no popup position: ' . ($why // "size ${w}x$h"));
                close_notification($id);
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
