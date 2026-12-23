# Upload everything the run kept in the guest: results table, inventory, Settings logs, journal.
use Mojo::Base 'basetest', -signatures;
use testapi;

sub run ($self) {
    select_console 'root-virtio-terminal';
    script_run 'journalctl -b -o short-monotonic --no-pager > /var/tmp/oqa/journal.txt', timeout => 120;
    assert_script_run 'tar -C /var/tmp -czf /var/tmp/oqa-' . get_var('DESKTOP') . '.tar.gz oqa', timeout => 120;
    upload_logs '/var/tmp/oqa-' . get_var('DESKTOP') . '.tar.gz', timeout => 300;
}

sub test_flags ($self) { {fatal => 0} }

1;
