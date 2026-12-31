package rainbowutils;
use Mojo::Base -strict, -signatures;
use Exporter 'import';
use testapi;

our @EXPORT = qw(root_console desktop_console session_id user_run user_unit_active desktop
  compositor_name settings_binary record_row session_alive);

# The desktop under test: 'kde' or 'lavender'.
sub desktop () { get_required_var('DESKTOP') }

sub compositor_name () { desktop() eq 'kde' ? 'kwin_wayland' : 'mytop-composito' }

sub settings_binary () { desktop() eq 'kde' ? 'systemsettings' : 'lavender-settings' }

sub root_console () { select_console 'root-virtio-terminal' }

# The logind session of the test user, or '' if there is none.
sub session_id () {
    root_console();
    my $out = script_output(q{loginctl list-sessions --no-legend | awk '$3=="tester" && $4=="seat0" {print $1; exit}'; true},
        proceed_on_failure => 1);
    $out =~ s/\s+//g;
    return $out;
}

# Show the graphical screen of the test user's session.
sub desktop_console () {
    my $sid = session_id();
    my $vt = 1;
    if ($sid) {
        my $nr = script_output("loginctl show-session $sid -p VTNr --value; true", proceed_on_failure => 1);
        $nr =~ s/\s+//g;
        $vt = $nr if $nr =~ /^[1-6]$/;
    }
    select_console "tty$vt";
}

# Start a command in the test user's session the way the desktop starts apps: as a transient unit of the user's
# service manager, with the session's Wayland display (openqa/guest/oqa-user-run).
sub user_run ($name, $cmd) {
    root_console();
    assert_script_run("oqa-user-run $name $cmd", timeout => 60);
}

sub user_unit_active ($name) {
    root_console();
    return script_run("systemctl --user -M tester@ is-active -q oqa-$name.service") == 0;
}

# Are the compositor and the shell of the test user's session still running? Checks that need the desktop
# record "not run" instead of a misleading result when they are not.
sub session_alive () {
    root_console();
    my $comp = compositor_name();
    return script_run("pgrep -u tester -x $comp >/dev/null && pgrep -u tester -x 'lavender-shell|plasmashell' >/dev/null") == 0;
}

# One line of the machine-readable result table, kept in the guest and uploaded by the last module.
sub record_row ($check, $result, $detail = '') {
    root_console();
    $detail =~ s/[\t\n]/ /g;
    $detail =~ s/'/'"'"'/g;
    script_run("printf '%s\\t%s\\t%s\\t%s\\n' '" . desktop() . "' '$check' '$result' '$detail' >> /var/tmp/oqa/results.tsv");
}

1;
