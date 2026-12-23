# Log in as root on the guest's first virtio console (hvc0). Every later module runs its guest commands here,
# so nothing is typed into the desktop under test.
use Mojo::Base 'basetest', -signatures;
use testapi;

sub run ($self) {
    select_console 'root-virtio-terminal';
    my $prompt;
    for (1 .. 40) {
        type_string "\n";
        if (wait_serial(qr/login:\s*$/, timeout => 15, quiet => 1)) { $prompt = 1; last }
    }
    die "no login prompt on the virtio console (hvc0)\n" unless $prompt;
    type_string "root\n";
    wait_serial(qr/Password:\s*$/i, timeout => 30) or die "no password prompt on hvc0\n";
    type_password;
    type_string "\n";
    wait_serial(qr/[#\$]\s*$/, timeout => 60) or die "root login on hvc0 failed\n";
    # A plain shell: Fedora's profile adds terminal escape sequences (OSC 3008 context, bracketed paste) around
    # every command, which would end up in script_output.
    type_string "exec env TERM=dumb INPUTRC=/dev/null bash --noprofile --norc\n";
    sleep 2;
    type_string "export PS1='# ' PS0= PROMPT_COMMAND= SYSTEMD_PAGER= PAGER=cat SYSTEMD_COLORS=0 LANG=C.UTF-8 PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin; stty cols 250 -echoctl\n";
    wait_serial(qr/# $/, timeout => 30) or die "shell prompt not set\n";
    assert_script_run 'mkdir -p /var/tmp/oqa/settings /var/tmp/oqa/inventory && : > /var/tmp/oqa/results.tsv';
    assert_script_run 'cat /etc/oqa-image.txt';
}

sub test_flags ($self) { {fatal => 1} }

1;
