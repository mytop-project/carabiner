# Alpine 3.23 hosted compositor

The stock 3.23 wlroots 0.19.2 renderer crashes while tearing down after
dynamic virtual-output rendering (including on both native x86_64 and
aarch64). The 3.24 stock 0.19.3 package passed those exact tests.

The upstream 0.19.2 source commit and exact upstream buffer-finalization
fix are pinned in the preparation/build scripts. The diff is checked
before applying without fuzz. Build wlroots as a private static archive
with the official Alpine feature dependencies; only Carabiner links it.
Do not install or replace a system-wide wlroots library. The package
contains the upstream MIT license notice and exact source/patch receipt.

The native build and clean signed installation tests reject a dynamic
wlroots dependency or installed distribution wlroots package. All
original capture, input, guest separation, clipboard, task and
dynamic-output assertions (including ordinary nonzero compositor exit
after host disconnect) remain unchanged. The 3.24 profile continues to
use its stock library. Retire this backport when the distribution offers
a fixed, equivalently qualified wlroots library.
