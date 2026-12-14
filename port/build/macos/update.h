#import <Foundation/Foundation.h>

// Returns YES when the replacement launcher has started and this process should exit.
BOOL halo3_check_for_update(NSBundle *bundle, NSString *profile, int profile_lock, BOOL requested);
