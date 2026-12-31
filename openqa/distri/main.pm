# openQA test distribution for the Lavender desktop, compared with stock KDE Plasma on the same Fedora install
# (tracker issues #1003, #1006). Run by .github/workflows/openqa.yml through isotovideo, with DESKTOP=kde or
# DESKTOP=lavender against one prepared image (openqa/prepare-image.sh).
use Mojo::Base -strict;
use testapi;
use autotest;
use lib testapi::get_required_var('CASEDIR') . '/lib';
use rainbowdistribution;

testapi::set_distribution(rainbowdistribution->new);
$testapi::password = get_var('PASSWORD', 'openqa');

my @modules = qw(console_login session_start session_health inventory app_crash lock_unlock launch_feedback);
push @modules, 'settings_walk' unless get_var('SKIP_SETTINGS_WALK');
# Input and notification checks (tracker #1017) before the session restore check, which logs out and back in.
push @modules, qw(input_drag notification_dismiss) unless get_var('SKIP_INPUT_CHECKS');
push @modules, 'session_restore' unless get_var('SKIP_SESSION_RESTORE');
push @modules, 'collect_logs';
autotest::loadtest("tests/$_.pm") for @modules;

1;
