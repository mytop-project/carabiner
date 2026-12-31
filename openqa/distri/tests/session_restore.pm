# Session restore (tracker #1017, piece J's request): open Dolphin and Konsole from the launcher, maximise Konsole,
# log out through the desktop's own Log Out, log back in, and see whether the apps come back. Then the same with
# "Start with an empty session" set, where nothing may come back. Stock KDE is the reference.
# Log out: KDE through ksmserver's org.kde.Shutdown.logout (what Leave > Log Out ends in, without the prompt);
# Lavender by quitting plasmashell cleanly, which is what its Log Out action does.
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

my $apps = 'dolphin konsole';

sub launch ($vt, $name) {
    select_console "tty$vt";
    send_key 'alt-f1';
    sleep 3;
    type_string $name, max_interval => 30;
    sleep 3;
    send_key 'ret';
    sleep 6;
}

sub vt () {
    my $sid = session_id();
    my $vt = script_output("loginctl show-session $sid -p VTNr --value; true", proceed_on_failure => 1);
    $vt =~ s/\s+//g;
    return $vt =~ /^[1-6]$/ ? $vt : 1;
}

sub running ($name) { script_run("pgrep -u tester -x $name >/dev/null") == 0 }

sub log_out ($vt) {
    my $comp = compositor_name();
    if (desktop() eq 'kde') {
        root_console();
        script_run 'busctl --user -M tester@ call org.kde.Shutdown /Shutdown org.kde.Shutdown logout', timeout => 30;
    } else {
        # Lavender's Log Out action quits plasmashell (lavender-workspace shell/main.cpp, quitMytopSession),
        # and the compositor ends the session when the shell exits cleanly. plasmashell quits the same way on
        # SIGTERM ("Quit on SIGTERM to properly save state"), which avoids driving the dialog blind.
        root_console();
        script_run q{pkill -TERM -u tester -x 'lavender-shell|plasmashell'};
    }
    root_console();
    return script_run("( for i in \$(seq 60); do pgrep -u tester -x $comp >/dev/null || exit 0; sleep 1; done; exit 1 )", timeout => 90) == 0;
}

sub log_in () {
    root_console();
    assert_script_run 'systemctl restart display-manager.service', timeout => 120;
    my $comp = compositor_name();
    my $up = script_run("( for i in \$(seq 180); do pgrep -u tester -x $comp >/dev/null && pgrep -u tester -x 'lavender-shell|plasmashell' >/dev/null && exit 0; sleep 1; done; exit 1 )", timeout => 240) == 0;
    sleep 40 if $up;
    return $up;
}

sub state_files ($tag) {
    script_run qq{for f in \$(find /home/tester -name plasmasessionrestorestaterc -o -name session-restore.v1 2>/dev/null); do echo "== \$f (\$(stat -c %a \$f))"; head -n 60 "\$f"; done > /var/tmp/oqa/session-restore-$tag.txt 2>&1}, timeout => 60;
}

sub round ($tag, $expect_back) {
    root_console();
    my $vt = vt();
    script_run "pkill -u tester -x dolphin; pkill -u tester -x konsole; sleep 2";
    launch($vt, $_) for split / /, $apps;
    # Konsole was opened last, so it is the active window: maximise it (KDE's default Meta+PgUp).
    send_key 'super-pgup';
    sleep 2;
    save_screenshot;
    record_info("$tag-before", 'Dolphin and Konsole open, Konsole maximised');
    root_console();
    my @opened = grep { running($_) } split / /, $apps;
    unless (@opened == 2) {
        record_row("session restore ($tag)", 'fail', 'could not open both apps from the launcher: ' . join(',', @opened));
        return 0;
    }
    unless (log_out($vt)) {
        record_row("session restore ($tag)", 'fail', 'Log Out did not end the session within 60 s');
        select_console "tty$vt";
        save_screenshot;
        send_key 'esc';
        return 0;
    }
    state_files($tag =~ s{ }{-}gr);
    unless (log_in()) {
        record_row("session restore ($tag)", 'fail', 'logging back in failed');
        return 0;
    }
    root_console();
    sleep 10;
    my @back = grep { running($_) } split / /, $apps;
    select_console 'tty' . vt();
    save_screenshot;
    record_info("$tag-after", 'after logging back in; back: ' . (join(',', @back) || 'none'));
    root_console();
    my $ok = $expect_back ? @back == 2 : @back == 0;
    record_row("session restore ($tag)", $ok ? 'pass' : 'fail',
        ($expect_back ? 'expected both back' : 'expected none back') . '; back: ' . (join(',', @back) || 'none'));
    return 1;
}

sub run ($self) {
    unless (session_alive()) {
        record_row('session restore (previous session)', 'not run', 'the desktop session is not running');
        return;
    }
    root_console();
    script_run 'pkill -u tester -f oqa-; sleep 2';
    round('previous session', 1) or return;
    # "When logging in: Start with an empty session" (System Settings, Session, Desktop Session).
    # Lavender keeps its settings in its own config home (mytop-lavender-env).
    my $cfg = desktop() eq 'kde' ? '/home/tester/.config' : '/home/tester/.local/share/lavender/session/config';
    script_run "runuser -u tester -- env XDG_CONFIG_HOME=$cfg kwriteconfig6 --file ksmserverrc --group General --key loginMode emptySession";
    round('empty session', 0);
    script_run "runuser -u tester -- env XDG_CONFIG_HOME=$cfg kwriteconfig6 --file ksmserverrc --group General --key loginMode --delete";
}

sub test_flags ($self) { {fatal => 0} }

1;
