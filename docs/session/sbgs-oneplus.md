# SpongeBob Game Station 4.9.0 on OnePlus 12

The tested APK is the existing local 4.9.0 variant, version code 501, converted to com.BlueArk.SBGS.rb by RetroBug build 598. It runs Unity 5.5.4p5 with the Mono backend (Assembly-CSharp.dll and libmono.so) and 32-bit ARMv7 native libraries. The earlier 3.4.0 results concern a different APK.

## Reproducing startup

1. Convert the 4.9.0 APK with runtime generation 41. The package rule keeps the original Android target of 25. Target 30 reached the title but failed the network check. The game uses unencrypted HTTP for lookup and content delivery.
2. Launch from a cold start and allow time for initial compilation. The Firebase worker requires inotify_init1 and inotify_add_watch. Without those calls the screen stayed white after four swaps.
3. Allow the game to fetch its 15 startup bundles. The sound bundle failed twice at 7/15 when ARM syscall 92 returned ENOSYS. With truncate implemented, Unity successfully sizes its temporary archive and continues.

The OnePlus host I/O suite passed all 64 checks including file creation events and resizing. The launcher Java suite also passed. No tablet cache or save was used for this test.

## Verified gameplay

All 15 initial downloads completed. Guest play with the suggested name Octavius reached Link. Two successful swipes changed the score from zero to 303 and then 776. The round ended normally. A force-stop and cold launch restored the guest profile, 776 points and 37% level progress. No other modes were exercised. The OnePlus was left at Ready. The 787 Java checks and 64 device checks passed.
