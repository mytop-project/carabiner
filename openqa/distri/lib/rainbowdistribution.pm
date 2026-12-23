package rainbowdistribution;
use Mojo::Base 'distribution', -signatures;
use testapi ();

# Two consoles: the root shell on the guest's first virtio console (hvc0, a getty started by systemd's
# getty generator), and the graphical screen. The graphical screen is a tty console whose VT is set once the
# session is known (rainbowutils::desktop_console), the way Fedora's own openQA tests find the desktop VT.
sub init ($self) {
    $self->add_console('root-virtio-terminal', 'virtio-terminal', {});
    $self->add_console("tty$_", 'tty-console', {tty => $_}) for 1 .. 6;
}

1;
