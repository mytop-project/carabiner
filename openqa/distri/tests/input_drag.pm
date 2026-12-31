# Dragging (tracker #1017): Mech's pointer and touch drags, on volume sliders above all, do not move them. A stock
# Qt Quick slider, full screen in the desktop under test, is dragged with three real input devices: the VM's
# absolute pointer (QEMU's tablet, as a VNC mouse, one move), and a relative mouse and a touchscreen made through
# uinput (openqa/guest/oqa-input), so the desktop gets them from libinput. Then all three again at a 150 % display
# scale. (A uinput clickpad gave no press on KDE either, so it is not a check.) The app logs what it received; the
# check passes when the value followed the drag after the press.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;
use Time::HiRes 'sleep';

sub slider_result ($unit) {
    root_console();
    return script_output("oqa-input slider-result $unit; true", proceed_on_failure => 1);
}

# One drag with one device on a fresh slider app; records a row. Returns false when the session ended.
sub pids () {
    root_console();
    my $out = script_output('oqa-input pids; true', proceed_on_failure => 1);
    $out =~ s/^\s+|\s+$//g;
    return $out;
}

# Records whether the compositor and the shell are the same processes as before an action, with the logs if not.
sub kept ($what, $before) {
    sleep 8;
    my $after = pids();
    my $same = $after eq $before;
    record_row("$what keeps the session", $same ? 'pass' : 'fail', "processes $before -> $after");
    script_run("oqa-input dump '$what'") unless $same;
    return $same;
}

sub drag ($qml, $gesture, $label, $scale) {
    my $before = pids();
    my $name = "slider-$gesture-" . ($label =~ s/\W+/-/gr);
    my $unit = "oqa-$name";
    user_run($name, "$qml /usr/local/share/oqa/oqa-slider.qml");
    sleep 6;
    my $ready = slider_result($unit);
    my ($w, $h, $dpr, $tx, $tw, $y) = $ready =~ /ready=(\d+)x(\d+) dpr=([\d.]+) track=([\d.]+)\+([\d.]+) y=(\d+)/;
    unless (defined $y) {
        record_row("drag a slider: $gesture$label", 'not run', 'the slider app did not come up');
        record_info("slider $gesture$label", $ready);
        script_run "systemctl --user -M tester@ stop $unit";
        return session_alive();
    }
    # The app reports logical coordinates; the VNC pointer and the touchscreen axes are in pixels. Qt may round its
    # own device pixel ratio, so convert with the display's scale.
    my ($x0, $x1, $py) = map { int($_ * $scale) } ($tx + 0.1 * $tw, $tx + 0.8 * $tw, $y);
    my ($pw, $ph) = (int($w * $scale + 0.5), int($h * $scale + 0.5));
    if ($gesture eq 'tablet') {
        # os-autoinst's own drag: press, one move to the end, release.
        desktop_console();
        mouse_drag(startx => $x0, starty => $py, endx => $x1, endy => $py, button => 'left');
    } elsif ($gesture eq 'mouse') {
        desktop_console();
        mouse_set($x0, $py);
        sleep 0.5;
        root_console();
        script_run('oqa-input mouse-drag ' . ($x1 - $x0) . ' 25', timeout => 60);
    } else {
        root_console();
        script_run("oqa-input touch-drag $x0 $py $x1 $py 20 $pw $ph", timeout => 60);
    }
    sleep 2;
    desktop_console();
    save_screenshot;
    my $out = slider_result($unit);
    my ($press, $release, $moves) = $out =~ /press=([\d.]+|None) release=([\d.]+|None) moves=(\d+)/;
    my $ok = defined $moves && $press ne 'None' && $release ne 'None' && $moves > 0 && $release - $press >= 30;
    # Keep the row short: the serial console does not echo long command lines back reliably.
    my ($summary) = $out =~ /(presses=.*)$/m;
    $summary //= 'no result';
    $summary =~ s/deactivated_while_used=/deactivated=/;
    record_row("drag a slider: $gesture$label", $ok ? 'pass' : 'fail', "scale $scale, Qt dpr $dpr, px $x0 to $x1; $summary");
    record_info("slider $gesture$label", $out);
    root_console();
    script_run "systemctl --user -M tester@ stop $unit";
    kept("the $gesture$label drag", $before);
    return session_alive();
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
        return unless drag($qml, $gesture, '', 1);
    }
    # A touchscreen coming and going changes tablet-mode availability (KWin 6.8.4 rule); try it untouched.
    my $plugged = pids();
    script_run('oqa-input touch-hotplug 1024 768', timeout => 60);
    return unless kept('plugging a touchscreen in and out', $plugged) || session_alive();
    # Mech's laptop runs a fractional scale; repeat at 150 %.
    my $set = script_output('oqa-input set-scale 1.5; true', proceed_on_failure => 1, timeout => 90);
    record_info('scale 1.5', $set);
    my ($before, $after) = $set =~ /^processes (.*) -> (.*)$/m;
    record_row('changing the display scale keeps the session', (defined $after && $before eq $after) ? 'pass' : 'fail',
        'processes ' . ($before // '?') . ' -> ' . ($after // '?') . ($set =~ /^none/m ? '; kscreen-doctor listing failed' : ''));
    if ($set =~ /^none/m || !session_alive()) {
        record_row("drag a slider: $_ at 150%", 'not run', 'could not set the display scale') for @gestures;
        return;
    }
    sleep 5;
    for my $gesture (@gestures) {
        return unless drag($qml, $gesture, ' at 150%', 1.5);
    }
    script_run('oqa-input set-scale 1', timeout => 90);
}

1;
