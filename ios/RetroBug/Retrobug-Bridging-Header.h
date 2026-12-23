// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The engine's C surface, for Swift. See platform/ios/rb_ios.h.
#import "rb_ios.h"

#import <UIKit/UIKit.h>
void RBDrawWallpaper(int theme);
void RBDrawMascot(UIImage * _Nonnull hills, UIImage * _Nonnull word, int theme, int index, int ms, int duration,
                  float mouth, float breeze);
