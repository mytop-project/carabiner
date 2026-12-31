# Dragging (tracker #1017): Mech's pointer and touch drags, on volume sliders above all, do not move them. A stock
# Qt Quick slider, full screen in the desktop under test, is dragged with three real input devices: the VM's
# absolute pointer (QEMU's tablet, as a VNC mouse), a relative USB-style mouse and a touchscreen, the last two
# kernel devices made through uinput (openqa/guest/oqa-input), so the desktop gets them from libinput. The app
# logs what it received; the check passes when the value followed the drag after the press.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;
use Time::HiRes 'sleep';

sub slider_result ($unit) {
    root_console();
    return script_output("oqa-input slider-result $unit; true", proceed_on_failure => 1);
}

sub run ($self) {
    my @gestures = qw(tablet mouse touch);
    unless (session_alive()) {
        record_row("drag a slider: $_", 'not run', 'the desktop session is not running') for @gestures;
        return;
    }
    root_console();
    script_run 'modprobe uinput; ls -l /dev/uinput';
    my $qml = script_output('for q in /usr/lib64/qt6/bin/qml /usr/bin/qml6 /usr/bin/qml; do [ -x $q ] && { echo $q; break; }; done; true',
        proceed_on_failure => 1);
    $qml =~ s/\s+//g;
    unless ($qml && script_run('test -c /dev/uinput && test -x /usr/local/bin/oqa-input') == 0) {
        record_row("drag a slider: $_", 'not run', 'no qml runtime or uinput in the test image') for @gestures;
        return;
    }
    for my $gesture (@gestures) {
        my $unit = "oqa-slider-$gesture";
        user_run("slider-$gesture", "$qml /usr/local/share/oqa/oqa-slider.qml");
        sleep 6;
        my $ready = slider_result($unit);
        my ($w, $h, $tx, $tw, $y) = $ready =~ /ready=(\d+)x(\d+) dpr=\S+ track=([\d.]+)\+([\d.]+) y=(\d+)/;
        unless (defined $y) {
            record_row("drag a slider: $gesture", 'not run', "the slider app did not come up: $ready");
            script_run "systemctl --user -M tester@ stop $unit";
            next;
        }
        my $x0 = int($tx + 0.1 * $tw);
        my $x1 = int($tx + 0.8 * $tw);
        if ($gesture eq 'tablet') {
            desktop_console();
            mouse_set($x0, $y);
            sleep 0.5;
            query_isotovideo('backend_mouse_button', {button => 'left', bstate => 1});
            sleep 0.2;
            for my $i (1 .. 20) {
                mouse_set(int($x0 + ($x1 - $x0) * $i / 20), $y);
                sleep 0.05;
            }
            sleep 0.2;
            save_screenshot;
            query_isotovideo('backend_mouse_button', {button => 'left', bstate => 0});
        } elsif ($gesture eq 'mouse') {
            desktop_console();
            mouse_set($x0, $y);
            sleep 0.5;
            root_console();
            script_run('oqa-input mouse-drag ' . ($x1 - $x0) . ' 20', timeout => 60);
        } else {
            root_console();
            script_run("oqa-input touch-drag $x0 $y $x1 $y 20 $w $h", timeout => 60);
        }
        sleep 2;
        desktop_console();
        save_screenshot;
        my $out = slider_result($unit);
        my ($press, $release, $moves) = $out =~ /press=([\d.]+|None) release=([\d.]+|None) moves=(\d+)/;
        my $ok = defined $moves && $press ne 'None' && $release ne 'None' && $moves > 0 && $release - $press >= 30;
        my ($summary) = $out =~ /^(ready=.*)$/m;
        record_row("drag a slider: $gesture", $ok ? 'pass' : 'fail',
            "from x=$x0 to x=$x1 at y=$y; " . ($summary // $out));
        record_info("slider $gesture", $out);
        root_console();
        script_run "systemctl --user -M tester@ stop $unit";
        sleep 2;
        unless (session_alive()) {
            record_row('session survives the drag checks', 'fail', "the session ended after the $gesture drag");
            return;
        }
    }
}

1;
