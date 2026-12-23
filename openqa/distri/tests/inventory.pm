# What the session offers, for the KDE-vs-Lavender diff: Wayland globals an ordinary app sees, names and
# KWin objects on the login bus, user units, processes, Settings modules and widgets (openqa/guest/oqa-inventory).
use Mojo::Base 'basetest', -signatures;
use testapi;
use rainbowutils;

sub run ($self) {
    root_console();
    assert_script_run 'oqa-inventory /var/tmp/oqa/inventory', timeout => 300;
    assert_script_run 'ls -l /var/tmp/oqa/inventory';
    my $globals = script_output('wc -l < /var/tmp/oqa/inventory/wayland-globals.txt; true', proceed_on_failure => 1);
    $globals =~ s/\s+//g;
    record_row('inventory', 'pass', "$globals Wayland globals");
}

sub test_flags ($self) { {fatal => 0} }

1;
