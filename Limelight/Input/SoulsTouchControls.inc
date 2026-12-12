//
//  SoulsTouchControls.inc
//  Moonlight (touch fork)
//
//  A touch layout built for third-person action games like Elden Ring.
//  Included directly into OnScreenControls.m so no Xcode project changes are needed.
//
//  Left side:  a floating movement stick that appears wherever your thumb lands.
//              Push it past the ring to sprint (holds B).
//  Right side: empty space is a camera trackpad (drag to look, quick tap to lock on).
//              Action buttons sit in an arc around the right thumb.
//  Top:        d-pad, pouch shortcuts, mode toggle, menu, map, crouch, two-hand.
//
//  Two modes, switched with the Mode button:
//    Melee:  Attack RB, Heavy RT, Guard LB (hold, flick up = guard counter), Skill LT
//    Spells: Cast R RB, Cast L LB, Next Spell (d-pad up) in place of Skill.
//            Drag a finger that's holding a Cast button to aim the camera.
//  Both:   Dodge/sprint B, Jump A, Item X, Use Y, Lock R3.
//
//  Combo buttons (tap):
//    2H-R = Y then RB, 2H-L = Y then LB, Pouch = Y then d-pad direction.
//

typedef NS_ENUM(NSInteger, SoulsTrigger) {
    SoulsTriggerNone,
    SoulsTriggerLeft,
    SoulsTriggerRight,
};

@interface SoulsAction : NSObject
@property (nonatomic, copy) NSString* title;
@property (nonatomic) int flags;
@property (nonatomic) SoulsTrigger trigger;
@property (nonatomic) int comboFlags;      // non-zero: tap macro, flags first, then comboFlags
@property (nonatomic) BOOL aimDrag;        // dragging while held also moves the camera
@property (nonatomic) BOOL counterFlick;   // flicking up while held pulses RT (guard counter)
@property (nonatomic) BOOL modeToggle;
@property (nonatomic) BOOL dodgeTap;       // quick B press on touch down (rolls right away)
@property (nonatomic) int camStep;         // -1 / +1: change camera sensitivity
@property (nonatomic) BOOL camStyleToggle; // switch between Swipe and Stick camera
@end

@implementation SoulsAction
+ (instancetype) title:(NSString*)title flags:(int)flags trigger:(SoulsTrigger)trigger {
    SoulsAction* a = [[SoulsAction alloc] init];
    a.title = title;
    a.flags = flags;
    a.trigger = trigger;
    return a;
}
@end

@interface SoulsButton : NSObject
@property (nonatomic, copy) NSString* key;
@property (nonatomic) SoulsAction* melee;
@property (nonatomic) SoulsAction* spell;   // nil: same as melee
@property (nonatomic) CALayer* layer;
@property (nonatomic) CATextLayer* label;
@property (nonatomic) CGPoint center;
@property (nonatomic) CGFloat radius;
@property (nonatomic) BOOL primary;
@property (nonatomic, weak) UITouch* touch;
@property (nonatomic) SoulsAction* active;  // action captured at touch down
@property (nonatomic) CGPoint touchStart;
@property (nonatomic) BOOL aiming;
@property (nonatomic) BOOL flickFired;
@end

@implementation SoulsButton
@end

@interface SoulsTouchControls : NSObject
- (instancetype) initWithView:(UIView*)view controllerSupport:(ControllerSupport*)cs controller:(Controller*)controller;
- (void) show;
- (void) hide;
- (void) layout;
- (BOOL) touchesBegan:(NSSet*)touches;
- (BOOL) touchesMoved:(NSSet*)touches;
- (BOOL) touchesEnded:(NSSet*)touches;
@end

// Tunables. Points are iOS points (about 1/163 inch on iPhone).
static const CGFloat SOULS_STICK_RADIUS = 58;          // full deflection distance
static const CGFloat SOULS_SPRINT_DISTANCE = 82;       // past this, sprint (hold B)
static const CGFloat SOULS_STICK_TRAIL = 96;           // stick base follows the thumb past this
static const CGFloat SOULS_STICK_DEADZONE = 0.12;
static const NSTimeInterval SOULS_SPRINT_MIN_HOLD = 0.45; // releasing B sooner than this would roll
// Camera has two styles, switched in-stream and saved:
//  Swipe: the camera moves only while the finger moves (speed of the drag sets the turn rate)
//  Stick: a floating right stick; distance from where you touched sets the turn rate,
//         and it keeps turning while you hold
static const CGFloat SOULS_SWIPE_FULL_SPEED = 400;     // drag speed (pt/s) for full deflection at 1x
static const CGFloat SOULS_CAM_STICK_RADIUS = 55;      // drag distance for full deflection at 1x
static const CGFloat SOULS_CAM_STICK_DEADZONE = 0.08;
static const CGFloat SOULS_CAMERA_MIN_OUTPUT = 0.20;   // gets past the game's own stick dead zone
static const CGFloat SOULS_SENS_DEFAULT = 1.0;
static const CGFloat SOULS_SENS_MIN = 0.25;
static const CGFloat SOULS_SENS_MAX = 4.0;
static const CGFloat SOULS_SENS_STEP = 0.25;
static NSString* const SOULS_SENS_KEY = @"SoulsCameraSensitivity";
static NSString* const SOULS_CAM_STYLE_KEY = @"SoulsCameraStickStyle";
static const NSTimeInterval SOULS_TAP_TIME = 0.22;
static const CGFloat SOULS_TAP_SLOP = 12;
static const CGFloat SOULS_AIM_SLOP = 10;              // drag this far on a Cast button before aiming
static const CGFloat SOULS_FLICK_DISTANCE = 34;        // upward flick on Guard for a guard counter
static const NSTimeInterval SOULS_COMBO_GAP = 0.06;    // between the two presses of a combo
static const NSTimeInterval SOULS_COMBO_HOLD = 0.16;   // how long a combo is held

@implementation SoulsTouchControls {
    __weak UIView* _view;
    ControllerSupport* _cs;
    Controller* _controller;
    BOOL _visible;
    BOOL _spellMode;

    NSMutableArray<SoulsButton*>* _buttons;

    // Movement stick
    CALayer* _stickBase;
    CALayer* _stickKnob;
    __weak UITouch* _moveTouch;
    CGPoint _stickOrigin;
    BOOL _sprintHeld;
    BOOL _sprintSuppressed;   // B let go briefly so a dodge registers while sprinting
    NSInteger _dodgeGeneration;
    NSDate* _sprintStart;
    NSInteger _sprintGeneration;

    // Camera
    __weak UITouch* _camTouch;
    BOOL _camFromButton;
    CGPoint _camStart;
    NSTimeInterval _camStartTime;
    CGFloat _camAccX, _camAccY;     // movement since the last frame
    CGFloat _camOutX, _camOutY;     // current stick output, -1..1
    BOOL _camStickStyle;
    CALayer* _camBase;
    CALayer* _camKnob;
    CGFloat _camSens;
    CATextLayer* _toast;
    NSInteger _toastGeneration;
    BOOL _camMovedTooFar;
    CADisplayLink* _displayLink;

    // Timed presses (lock-on tap, combos, guard counter)
    int _pulseFlags;
    unsigned char _pulseRT;
    NSInteger _pulseGeneration;

    // Touches that hit nothing useful; swallowed so they don't move the mouse
    NSMutableSet* _ignoredTouches;

#if !TARGET_OS_TV
    UIImpactFeedbackGenerator* _haptics;
    UIImpactFeedbackGenerator* _strongHaptics;
#endif
}

- (instancetype) initWithView:(UIView*)view controllerSupport:(ControllerSupport*)cs controller:(Controller*)controller {
    self = [super init];
    _view = view;
    _cs = cs;
    _controller = controller;
    _buttons = [[NSMutableArray alloc] init];
    _ignoredTouches = [[NSMutableSet alloc] init];
#if !TARGET_OS_TV
    _haptics = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    _strongHaptics = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
#endif

    SoulsAction* a;
    SoulsAction* s;

    // Right thumb cluster
    s = [SoulsAction title:@"Cast R\nRB" flags:RB_FLAG trigger:SoulsTriggerNone]; s.aimDrag = YES;
    [self addKey:@"attack" melee:[SoulsAction title:@"Attack\nRB" flags:RB_FLAG trigger:SoulsTriggerNone] spell:s primary:YES];

    [self addKey:@"heavy" melee:[SoulsAction title:@"Heavy\nRT" flags:0 trigger:SoulsTriggerRight] spell:nil primary:NO];

    a = [SoulsAction title:@"Guard\nLB ↑ctr" flags:LB_FLAG trigger:SoulsTriggerNone]; a.counterFlick = YES;
    s = [SoulsAction title:@"Cast L\nLB" flags:LB_FLAG trigger:SoulsTriggerNone]; s.aimDrag = YES;
    [self addKey:@"guard" melee:a spell:s primary:NO];

    [self addKey:@"skill" melee:[SoulsAction title:@"Skill\nLT" flags:0 trigger:SoulsTriggerLeft]
           spell:[SoulsAction title:@"Next\nSpell" flags:UP_FLAG trigger:SoulsTriggerNone] primary:NO];

    a = [SoulsAction title:@"Dodge\nB" flags:B_FLAG trigger:SoulsTriggerNone]; a.dodgeTap = YES;
    [self addKey:@"dodge" melee:a spell:nil primary:YES];
    [self addKey:@"jump" melee:[SoulsAction title:@"Jump\nA" flags:A_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"item" melee:[SoulsAction title:@"Item\nX" flags:X_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"use" melee:[SoulsAction title:@"Use\nY" flags:Y_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"lock" melee:[SoulsAction title:@"Lock\nR3" flags:RS_CLK_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];

    // Top row
    a = [SoulsAction title:@"Melee" flags:0 trigger:SoulsTriggerNone]; a.modeToggle = YES;
    s = [SoulsAction title:@"Spells" flags:0 trigger:SoulsTriggerNone]; s.modeToggle = YES;
    [self addKey:@"mode" melee:a spell:s primary:YES];
    [self addKey:@"map" melee:[SoulsAction title:@"Map" flags:BACK_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"menu" melee:[SoulsAction title:@"Menu" flags:PLAY_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"crouch" melee:[SoulsAction title:@"Crouch" flags:LS_CLK_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    a = [SoulsAction title:@"2H-R" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = RB_FLAG;
    [self addKey:@"2hr" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"2H-L" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = LB_FLAG;
    [self addKey:@"2hl" melee:a spell:nil primary:NO];

    // Camera sensitivity (top right)
    a = [SoulsAction title:@"Cam\u2212" flags:0 trigger:SoulsTriggerNone]; a.camStep = -1;
    [self addKey:@"camdown" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"Cam+" flags:0 trigger:SoulsTriggerNone]; a.camStep = 1;
    [self addKey:@"camup" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"Swipe" flags:0 trigger:SoulsTriggerNone]; a.camStyleToggle = YES;
    [self addKey:@"camstyle" melee:a spell:nil primary:NO];

    // D-pad (top left)
    [self addKey:@"up" melee:[SoulsAction title:@"▲" flags:UP_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"down" melee:[SoulsAction title:@"▼" flags:DOWN_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"left" melee:[SoulsAction title:@"◀" flags:LEFT_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];
    [self addKey:@"right" melee:[SoulsAction title:@"▶" flags:RIGHT_FLAG trigger:SoulsTriggerNone] spell:nil primary:NO];

    // Pouch (Y + d-pad), next to the d-pad
    a = [SoulsAction title:@"P▲" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = UP_FLAG;
    [self addKey:@"pup" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"P▼" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = DOWN_FLAG;
    [self addKey:@"pdown" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"P◀" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = LEFT_FLAG;
    [self addKey:@"pleft" melee:a spell:nil primary:NO];
    a = [SoulsAction title:@"P▶" flags:Y_FLAG trigger:SoulsTriggerNone]; a.comboFlags = RIGHT_FLAG;
    [self addKey:@"pright" melee:a spell:nil primary:NO];

    _stickBase = [CALayer layer];
    _stickBase.borderWidth = 2;
    _stickBase.borderColor = [UIColor colorWithWhite:1 alpha:0.45].CGColor;
    _stickBase.backgroundColor = [UIColor colorWithWhite:1 alpha:0.06].CGColor;
    _stickKnob = [CALayer layer];
    _stickKnob.backgroundColor = [UIColor colorWithWhite:1 alpha:0.35].CGColor;

    NSNumber* saved = [[NSUserDefaults standardUserDefaults] objectForKey:SOULS_SENS_KEY];
    _camSens = saved != nil ? saved.doubleValue : SOULS_SENS_DEFAULT;
    _camStickStyle = [[NSUserDefaults standardUserDefaults] boolForKey:SOULS_CAM_STYLE_KEY];
    [self button:@"camstyle"].melee.title = _camStickStyle ? @"Stick" : @"Swipe";
    [self restyle:[self button:@"camstyle"]];

    _camBase = [CALayer layer];
    _camBase.borderWidth = 2;
    _camBase.borderColor = [UIColor colorWithWhite:1 alpha:0.35].CGColor;
    _camBase.backgroundColor = [UIColor colorWithWhite:1 alpha:0.04].CGColor;
    _camKnob = [CALayer layer];
    _camKnob.backgroundColor = [UIColor colorWithWhite:1 alpha:0.25].CGColor;

    _toast = [CATextLayer layer];
    _toast.alignmentMode = kCAAlignmentCenter;
    _toast.foregroundColor = [UIColor whiteColor].CGColor;
    _toast.backgroundColor = [UIColor colorWithWhite:0 alpha:0.55].CGColor;
    _toast.cornerRadius = 10;
    _toast.contentsScale = [UIScreen mainScreen].scale;
    _toast.font = (__bridge CFTypeRef)[UIFont boldSystemFontOfSize:16];
    _toast.fontSize = 16;

    return self;
}

- (void) dealloc {
    [_displayLink invalidate];
}

- (void) addKey:(NSString*)key melee:(SoulsAction*)melee spell:(SoulsAction*)spell primary:(BOOL)primary {
    SoulsButton* b = [[SoulsButton alloc] init];
    b.key = key;
    b.melee = melee;
    b.spell = spell;
    b.primary = primary;

    b.layer = [CALayer layer];
    b.layer.borderWidth = primary ? 2 : 1.5;

    b.label = [CATextLayer layer];
    b.label.alignmentMode = kCAAlignmentCenter;
    b.label.foregroundColor = [UIColor colorWithWhite:1 alpha:0.85].CGColor;
    b.label.contentsScale = [UIScreen mainScreen].scale;
    b.label.font = (__bridge CFTypeRef)[UIFont boldSystemFontOfSize:11];
    b.label.fontSize = 11;
    b.label.wrapped = YES;
    [b.layer addSublayer:b.label];

    [_buttons addObject:b];
    [self restyle:b];
}

- (SoulsAction*) currentAction:(SoulsButton*)b {
    return (_spellMode && b.spell != nil) ? b.spell : b.melee;
}

- (SoulsButton*) button:(NSString*)key {
    for (SoulsButton* b in _buttons) {
        if ([b.key isEqualToString:key]) {
            return b;
        }
    }
    return nil;
}

// Spell-mode buttons get a blue tint so the mode is obvious at a glance
- (void) restyle:(SoulsButton*)b {
    BOOL pressed = b.touch != nil;
    BOOL spellTinted = _spellMode && b.spell != nil;
    CGFloat base = b.primary ? 0.14 : 0.09;
    CGFloat alpha = pressed ? 0.42 : base;
    UIColor* fill = spellTinted ? [UIColor colorWithRed:0.45 green:0.6 blue:1 alpha:alpha + 0.06]
                                : [UIColor colorWithWhite:1 alpha:alpha];
    UIColor* border = spellTinted ? [UIColor colorWithRed:0.6 green:0.75 blue:1 alpha:0.75]
                                  : [UIColor colorWithWhite:1 alpha:b.primary ? 0.6 : 0.45];
    b.layer.backgroundColor = fill.CGColor;
    b.layer.borderColor = border.CGColor;
    b.label.string = [self currentAction:b].title;
    [self layoutLabel:b];
}

- (void) layoutLabel:(SoulsButton*)b {
    NSString* title = b.label.string;
    CGFloat lines = (CGFloat)[title componentsSeparatedByString:@"\n"].count;
    CGFloat lineHeight = b.label.fontSize * 1.25;
    CGFloat textHeight = lineHeight * lines;
    CGFloat r = b.radius;
    b.label.frame = CGRectMake(0, r - textHeight / 2, r * 2, textHeight);
}

#pragma mark Layout

- (void) place:(NSString*)key at:(CGPoint)p radius:(CGFloat)r {
    SoulsButton* b = [self button:key];
    b.center = p;
    b.radius = r;
    b.layer.frame = CGRectMake(p.x - r, p.y - r, r * 2, r * 2);
    b.layer.cornerRadius = r;
    [self layoutLabel:b];
}

- (void) layout {
    UIView* view = _view;
    if (view == nil) {
        return;
    }

    CGRect bounds = view.bounds;
    UIEdgeInsets insets = view.safeAreaInsets;
    CGFloat left = bounds.origin.x + MAX(insets.left, 12);
    CGFloat right = CGRectGetMaxX(bounds) - MAX(insets.right, 12);
    CGFloat top = bounds.origin.y + MAX(insets.top, 8);
    CGFloat bottom = CGRectGetMaxY(bounds) - MAX(insets.bottom, 10);

    // Scale everything down a little on short screens (iPhone SE / mini)
    CGFloat s = MIN(1.0, (bottom - top) / 360.0);
    s = MAX(s, 0.78);

    for (SoulsButton* b in _buttons) {
        b.label.fontSize = 11 * s;
    }

    // Right thumb cluster, anchored on the Attack button in the bottom right
    CGPoint c = CGPointMake(right - 58 * s, bottom - 56 * s);
    [self place:@"attack" at:c radius:46 * s];
    [self place:@"heavy" at:CGPointMake(c.x, c.y - 108 * s) radius:34 * s];
    [self place:@"dodge" at:CGPointMake(c.x - 110 * s, c.y + 6 * s) radius:40 * s];
    [self place:@"jump" at:CGPointMake(c.x - 94 * s, c.y - 88 * s) radius:29 * s];
    [self place:@"item" at:CGPointMake(c.x - 208 * s, c.y + 22 * s) radius:27 * s];
    [self place:@"lock" at:CGPointMake(c.x - 172 * s, c.y - 58 * s) radius:26 * s];
    [self place:@"use" at:CGPointMake(c.x - 158 * s, c.y - 142 * s) radius:27 * s];
    [self place:@"skill" at:CGPointMake(c.x - 76 * s, c.y - 186 * s) radius:28 * s];
    [self place:@"guard" at:CGPointMake(c.x, c.y - 206 * s) radius:30 * s];

    // Top row, centered
    CGFloat midX = CGRectGetMidX(bounds);
    CGFloat rowY = top + 22 * s;
    CGFloat small = 21 * s;
    CGFloat gap = 48 * s;
    NSArray* row = @[@"mode", @"map", @"menu", @"crouch", @"2hr", @"2hl"];
    for (NSUInteger i = 0; i < row.count; i++) {
        CGFloat x = midX + ((CGFloat)i - (row.count - 1) / 2.0) * gap;
        [self place:row[i] at:CGPointMake(x, rowY) radius:small];
    }

    // Camera sensitivity, top right corner
    [self place:@"camup" at:CGPointMake(right - 22 * s, top + 22 * s) radius:20 * s];
    [self place:@"camdown" at:CGPointMake(right - 70 * s, top + 22 * s) radius:20 * s];
    [self place:@"camstyle" at:CGPointMake(right - 118 * s, top + 22 * s) radius:20 * s];
    _toast.frame = CGRectMake(CGRectGetMidX(bounds) - 100, CGRectGetMidY(bounds) - 50, 200, 30);

    // D-pad, top left
    CGPoint d = CGPointMake(left + 62 * s, top + 64 * s);
    CGFloat dr = 19 * s, dd = 36 * s;
    [self place:@"up" at:CGPointMake(d.x, d.y - dd) radius:dr];
    [self place:@"down" at:CGPointMake(d.x, d.y + dd) radius:dr];
    [self place:@"left" at:CGPointMake(d.x - dd, d.y) radius:dr];
    [self place:@"right" at:CGPointMake(d.x + dd, d.y) radius:dr];

    // Pouch, a smaller diamond to the right of the d-pad
    CGPoint pc = CGPointMake(d.x + 118 * s, d.y);
    CGFloat pr = 16 * s, pd = 30 * s;
    [self place:@"pup" at:CGPointMake(pc.x, pc.y - pd) radius:pr];
    [self place:@"pdown" at:CGPointMake(pc.x, pc.y + pd) radius:pr];
    [self place:@"pleft" at:CGPointMake(pc.x - pd, pc.y) radius:pr];
    [self place:@"pright" at:CGPointMake(pc.x + pd, pc.y) radius:pr];

    if (_moveTouch != nil) {
        [self drawStickAtOrigin:_stickOrigin knob:[_moveTouch locationInView:view]];
    }
}

- (void) show {
    UIView* view = _view;
    if (view == nil) {
        return;
    }
    _visible = YES;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    [self layout];
    for (SoulsButton* b in _buttons) {
        if (b.layer.superlayer == nil) {
            [view.layer addSublayer:b.layer];
        }
    }
    [CATransaction commit];
}

- (void) hide {
    _visible = NO;
    [self releaseEverything];
    for (SoulsButton* b in _buttons) {
        [b.layer removeFromSuperlayer];
    }
    [_stickBase removeFromSuperlayer];
    [_stickKnob removeFromSuperlayer];
    [_toast removeFromSuperlayer];
    [_camBase removeFromSuperlayer];
    [_camKnob removeFromSuperlayer];
}

#pragma mark Zones

- (BOOL) isMoveZone:(CGPoint)p {
    UIView* view = _view;
    CGRect b = view.bounds;
    // Left 45% of the screen, below the d-pad
    return p.x < b.origin.x + b.size.width * 0.45 && p.y > b.origin.y + b.size.height * 0.30;
}

- (BOOL) isCameraZone:(CGPoint)p {
    UIView* view = _view;
    CGRect b = view.bounds;
    return p.x >= b.origin.x + b.size.width * 0.45;
}

- (SoulsButton*) buttonAt:(CGPoint)p {
    SoulsButton* best = nil;
    CGFloat bestDist = CGFLOAT_MAX;
    for (SoulsButton* b in _buttons) {
        CGFloat dx = p.x - b.center.x, dy = p.y - b.center.y;
        CGFloat dist = sqrt(dx * dx + dy * dy);
        // A little extra slop so near-misses still count, less for the small buttons
        CGFloat slop = b.radius >= 25 ? 8 : 4;
        if (dist <= b.radius + slop && dist < bestDist) {
            best = b;
            bestDist = dist;
        }
    }
    return best;
}

#pragma mark Output

- (void) sendButtons {
    int flags = _pulseFlags;
    unsigned char lt = 0, rt = _pulseRT;
    for (SoulsButton* b in _buttons) {
        SoulsAction* a = b.active;
        if (b.touch == nil || a == nil || a.comboFlags != 0 || a.modeToggle || a.dodgeTap || a.camStep != 0 || a.camStyleToggle) {
            continue;
        }
        flags |= a.flags;
        if (a.trigger == SoulsTriggerLeft) lt = 0xFF;
        if (a.trigger == SoulsTriggerRight) rt = 0xFF;
    }
    if (_sprintHeld && !_sprintSuppressed) {
        flags |= B_FLAG;
    }
    [_cs updateButtonFlags:_controller flags:flags];
    [_cs updateTriggers:_controller left:lt right:rt];
    [_cs updateFinished:_controller];
}

- (void) haptic {
#if !TARGET_OS_TV
    [_haptics impactOccurred];
#endif
}

- (void) strongHaptic {
#if !TARGET_OS_TV
    [_strongHaptics impactOccurred];
#endif
}

// Press flags (and optionally RT) for a moment, after an optional delay
- (void) pulseFlags:(int)flags rt:(BOOL)rt after:(NSTimeInterval)delay hold:(NSTimeInterval)hold {
    __weak typeof(self) weakSelf = self;
    NSInteger generation = _pulseGeneration;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(delay * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (strongSelf == nil || strongSelf->_pulseGeneration != generation) {
            return;
        }
        strongSelf->_pulseFlags |= flags;
        if (rt) strongSelf->_pulseRT = 0xFF;
        [strongSelf sendButtons];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(hold * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            __strong typeof(weakSelf) innerSelf = weakSelf;
            if (innerSelf == nil || innerSelf->_pulseGeneration != generation) {
                return;
            }
            innerSelf->_pulseFlags &= ~flags;
            if (rt) innerSelf->_pulseRT = 0;
            [innerSelf sendButtons];
        });
    });
}

// Combo: hold the first button, add the second a moment later, then let go of both
- (void) runCombo:(SoulsAction*)a {
    NSTimeInterval total = SOULS_COMBO_GAP + SOULS_COMBO_HOLD;
    [self pulseFlags:a.flags rt:NO after:0 hold:total];
    [self pulseFlags:a.comboFlags rt:NO after:SOULS_COMBO_GAP hold:SOULS_COMBO_HOLD - 0.02];
}

- (void) showToast:(NSString*)text {
    UIView* view = _view;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _toast.string = text;
    if (_toast.superlayer == nil && view != nil) {
        [view.layer addSublayer:_toast];
    }
    [CATransaction commit];

    NSInteger generation = ++_toastGeneration;
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1.4 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (strongSelf != nil && strongSelf->_toastGeneration == generation) {
            [strongSelf->_toast removeFromSuperlayer];
        }
    });
}

- (void) changeSensitivity:(int)step {
    _camSens = MIN(SOULS_SENS_MAX, MAX(SOULS_SENS_MIN, _camSens + step * SOULS_SENS_STEP));
    [[NSUserDefaults standardUserDefaults] setDouble:_camSens forKey:SOULS_SENS_KEY];
    [self haptic];
    [self showToast:[NSString stringWithFormat:@"Camera %.2fx", _camSens]];
}

- (void) toggleCameraStyle:(SoulsButton*)b {
    _camStickStyle = !_camStickStyle;
    [[NSUserDefaults standardUserDefaults] setBool:_camStickStyle forKey:SOULS_CAM_STYLE_KEY];
    b.melee.title = _camStickStyle ? @"Stick" : @"Swipe";
    [self restyle:b];
    [self strongHaptic];
    [self showToast:_camStickStyle ? @"Camera: Stick (hold to turn)" : @"Camera: Swipe"];
}

// Roll as soon as the button is touched. If sprinting (B already held),
// let go of B for a moment first so the game sees a fresh tap.
- (void) dodge {
    NSInteger generation = ++_dodgeGeneration;
    NSTimeInterval gap = 0;
    if (_sprintHeld) {
        _sprintSuppressed = YES;
        [self sendButtons];
        gap = 0.035;
    }
    NSTimeInterval press = 0.08;
    [self pulseFlags:B_FLAG rt:NO after:gap hold:press];

    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((gap + press + 0.035) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (strongSelf == nil || strongSelf->_dodgeGeneration != generation || !strongSelf->_sprintSuppressed) {
            return;
        }
        strongSelf->_sprintSuppressed = NO;
        // Sprint picks up again; restart its timer so a quick release doesn't roll twice
        strongSelf->_sprintStart = [NSDate date];
        [strongSelf sendButtons];
    });
}

- (void) toggleMode {
    // Let go of everything the old mode was holding before relabeling
    for (SoulsButton* b in _buttons) {
        if (b.touch != nil && !b.active.modeToggle) {
            b.touch = nil;
            b.active = nil;
            b.aiming = NO;
        }
    }
    _spellMode = !_spellMode;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (SoulsButton* b in _buttons) {
        [self restyle:b];
    }
    [CATransaction commit];
    [self strongHaptic];
    [self sendButtons];
}

#pragma mark Movement stick

- (void) drawStickAtOrigin:(CGPoint)o knob:(CGPoint)k {
    UIView* view = _view;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    CGFloat r = SOULS_STICK_RADIUS;
    _stickBase.frame = CGRectMake(o.x - r, o.y - r, r * 2, r * 2);
    _stickBase.cornerRadius = r;
    _stickBase.borderColor = [UIColor colorWithWhite:1 alpha:_sprintHeld ? 0.9 : 0.45].CGColor;

    CGFloat dx = k.x - o.x, dy = k.y - o.y;
    CGFloat dist = sqrt(dx * dx + dy * dy);
    if (dist > r) {
        dx = dx / dist * r;
        dy = dy / dist * r;
    }
    CGFloat kr = 24;
    _stickKnob.frame = CGRectMake(o.x + dx - kr, o.y + dy - kr, kr * 2, kr * 2);
    _stickKnob.cornerRadius = kr;
    if (_stickBase.superlayer == nil) {
        [view.layer addSublayer:_stickBase];
        [view.layer addSublayer:_stickKnob];
    }
    [CATransaction commit];
}

- (void) updateMoveStick:(CGPoint)p {
    CGFloat dx = p.x - _stickOrigin.x, dy = p.y - _stickOrigin.y;
    CGFloat dist = sqrt(dx * dx + dy * dy);

    // Let the base trail the thumb so you never have to come back to center
    if (dist > SOULS_STICK_TRAIL) {
        CGFloat excess = dist - SOULS_STICK_TRAIL;
        _stickOrigin.x += dx / dist * excess;
        _stickOrigin.y += dy / dist * excess;
        dx = p.x - _stickOrigin.x;
        dy = p.y - _stickOrigin.y;
        dist = SOULS_STICK_TRAIL;
    }

    CGFloat x = dx / SOULS_STICK_RADIUS, y = dy / SOULS_STICK_RADIUS;
    CGFloat mag = sqrt(x * x + y * y);
    if (mag > 1) {
        x /= mag;
        y /= mag;
        mag = 1;
    }
    if (mag < SOULS_STICK_DEADZONE) {
        x = 0;
        y = 0;
    }
    [_cs updateLeftStick:_controller x:(short)(0x7FFE * x) y:(short)(0x7FFE * -y)];

    BOOL wantSprint = dist >= SOULS_SPRINT_DISTANCE;
    if (wantSprint && !_sprintHeld) {
        _sprintHeld = YES;
        _sprintStart = [NSDate date];
        _sprintGeneration++;
        [self haptic];
    } else if (!wantSprint && _sprintHeld) {
        [self endSprint];
    }

    [self drawStickAtOrigin:_stickOrigin knob:p];
}

- (void) endSprint {
    if (!_sprintHeld) {
        return;
    }
    NSTimeInterval held = -[_sprintStart timeIntervalSinceNow];
    if (held >= SOULS_SPRINT_MIN_HOLD) {
        _sprintHeld = NO;
        return;
    }
    // Releasing B too soon would make the character roll, so keep holding it
    // until the minimum time has passed, unless sprint started again meanwhile.
    NSInteger generation = _sprintGeneration;
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((SOULS_SPRINT_MIN_HOLD - held) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (strongSelf == nil || strongSelf->_sprintGeneration != generation) {
            return;
        }
        CGPoint p = strongSelf->_moveTouch != nil ? [strongSelf->_moveTouch locationInView:strongSelf->_view] : strongSelf->_stickOrigin;
        CGFloat dx = p.x - strongSelf->_stickOrigin.x, dy = p.y - strongSelf->_stickOrigin.y;
        if (strongSelf->_moveTouch != nil && sqrt(dx * dx + dy * dy) >= SOULS_SPRINT_DISTANCE) {
            return; // back in the sprint zone, keep sprinting
        }
        strongSelf->_sprintHeld = NO;
        [strongSelf sendButtons];
    });
}

#pragma mark Camera

- (void) startDisplayLink {
    if (_displayLink != nil) {
        return;
    }
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(cameraTick:)];
    [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
}

- (void) cameraTick:(CADisplayLink*)link {
    CFTimeInterval dt = link.targetTimestamp - link.timestamp;
    if (dt <= 0) {
        dt = 1.0 / 60.0;
    }

    CGFloat ox = 0, oy = 0;
    UIView* view = _view;
    UITouch* touch = _camTouch;

    if (_camStickStyle) {
        if (touch != nil && view != nil) {
            CGFloat radius = SOULS_CAM_STICK_RADIUS / _camSens;
            CGPoint p = [touch locationInView:view];
            CGFloat dx = p.x - _camStart.x, dy = p.y - _camStart.y;
            CGFloat dist = sqrt(dx * dx + dy * dy);
            // Anchor trails the finger so you never have to drag back across the screen
            CGFloat trail = radius * 1.6;
            if (dist > trail) {
                _camStart.x += dx / dist * (dist - trail);
                _camStart.y += dy / dist * (dist - trail);
                dx = p.x - _camStart.x;
                dy = p.y - _camStart.y;
            }
            ox = dx / radius;
            oy = dy / radius;
            [self drawCameraStickAt:_camStart knob:p radius:radius];
        }
        _camAccX = 0;
        _camAccY = 0;
    } else {
        CGFloat full = SOULS_SWIPE_FULL_SPEED / _camSens;
        ox = _camAccX / dt / full;
        oy = _camAccY / dt / full;
        _camAccX = 0;
        _camAccY = 0;
    }

    CGFloat mag = sqrt(ox * ox + oy * oy);
    if (mag > 1) {
        ox /= mag;
        oy /= mag;
        mag = 1;
    }
    CGFloat dead = _camStickStyle ? SOULS_CAM_STICK_DEADZONE : 0.01;
    if (mag > dead) {
        // Lift small outputs over the game's dead zone, keep direction
        CGFloat lifted = MIN(1.0, SOULS_CAMERA_MIN_OUTPUT + (1.0 - SOULS_CAMERA_MIN_OUTPUT) * mag);
        _camOutX = ox / mag * lifted;
        _camOutY = oy / mag * lifted;
    } else {
        _camOutX = 0;
        _camOutY = 0;
    }

    // Dragging up looks up
    [_cs updateRightStick:_controller x:(short)(0x7FFE * _camOutX) y:(short)(0x7FFE * -_camOutY)];
    [_cs updateFinished:_controller];

    if (touch == nil) {
        [_camBase removeFromSuperlayer];
        [_camKnob removeFromSuperlayer];
        if (_camOutX == 0 && _camOutY == 0) {
            [_displayLink invalidate];
            _displayLink = nil;
        }
    }
}

- (void) drawCameraStickAt:(CGPoint)o knob:(CGPoint)k radius:(CGFloat)r {
    UIView* view = _view;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _camBase.frame = CGRectMake(o.x - r, o.y - r, r * 2, r * 2);
    _camBase.cornerRadius = r;
    CGFloat dx = k.x - o.x, dy = k.y - o.y;
    CGFloat dist = sqrt(dx * dx + dy * dy);
    if (dist > r) {
        dx = dx / dist * r;
        dy = dy / dist * r;
    }
    CGFloat kr = 18;
    _camKnob.frame = CGRectMake(o.x + dx - kr, o.y + dy - kr, kr * 2, kr * 2);
    _camKnob.cornerRadius = kr;
    if (_camBase.superlayer == nil && view != nil) {
        [view.layer addSublayer:_camBase];
        [view.layer addSublayer:_camKnob];
    }
    [CATransaction commit];
}

- (void) beginCamera:(UITouch*)touch at:(CGPoint)p fromButton:(BOOL)fromButton {
    _camTouch = touch;
    _camFromButton = fromButton;
    _camStart = p;
    _camStartTime = touch.timestamp;
    _camMovedTooFar = NO;
    _camAccX = 0;
    _camAccY = 0;
    [self startDisplayLink];
}

#pragma mark Touches

- (BOOL) touchesBegan:(NSSet*)touches {
    if (!_visible) {
        return NO;
    }
    UIView* view = _view;
    BOOL buttonsChanged = NO;

    for (UITouch* touch in touches) {
        CGPoint p = [touch locationInView:view];

        SoulsButton* b = [self buttonAt:p];
        if (b != nil && b.touch == nil) {
            SoulsAction* a = [self currentAction:b];
            if (a.modeToggle) {
                [self toggleMode];
                b.touch = touch;
                b.active = a;
                continue;
            }
            if (a.camStyleToggle) {
                [self toggleCameraStyle:b];
                b.touch = touch;
                b.active = a;
                continue;
            }
            if (a.camStep != 0) {
                [self changeSensitivity:a.camStep];
                b.touch = touch;
                b.active = a;
                [self restyle:b];
                continue;
            }
            b.touch = touch;
            b.active = a;
            b.touchStart = p;
            b.aiming = NO;
            b.flickFired = NO;
            [self restyle:b];
            [self haptic];
            if (a.comboFlags != 0) {
                [self runCombo:a];
            } else if (a.dodgeTap) {
                [self dodge];
            }
            buttonsChanged = YES;
        } else if (b == nil && _moveTouch == nil && [self isMoveZone:p]) {
            _moveTouch = touch;
            _stickOrigin = p;
            [self updateMoveStick:p];
            [_cs updateFinished:_controller];
        } else if (b == nil && _camTouch == nil && [self isCameraZone:p]) {
            [self beginCamera:touch at:p fromButton:NO];
        } else {
            [_ignoredTouches addObject:touch];
        }
    }

    if (buttonsChanged) {
        [self sendButtons];
    }
    // Swallow every touch so nothing falls through to mouse emulation
    return YES;
}

- (BOOL) touchesMoved:(NSSet*)touches {
    if (!_visible) {
        return NO;
    }
    UIView* view = _view;
    BOOL sprintBefore = _sprintHeld;

    for (UITouch* touch in touches) {
        CGPoint p = [touch locationInView:view];
        CGPoint prev = [touch previousLocationInView:view];

        if (touch == _moveTouch) {
            [self updateMoveStick:p];
            continue;
        }

        if (touch == _camTouch) {
            _camAccX += p.x - prev.x;
            _camAccY += p.y - prev.y;
            CGFloat dx = p.x - _camStart.x, dy = p.y - _camStart.y;
            if (sqrt(dx * dx + dy * dy) > SOULS_TAP_SLOP) {
                _camMovedTooFar = YES;
            }
            continue;
        }

        for (SoulsButton* b in _buttons) {
            if (b.touch != touch) {
                continue;
            }
            SoulsAction* a = b.active;
            CGFloat dx = p.x - b.touchStart.x, dy = p.y - b.touchStart.y;

            // Cast buttons: once the finger slides, it also aims the camera
            if (a.aimDrag && !b.aiming && _camTouch == nil && sqrt(dx * dx + dy * dy) > SOULS_AIM_SLOP) {
                b.aiming = YES;
                [self beginCamera:touch at:p fromButton:YES];
            }

            // Guard: flick up while holding for a guard counter (RT)
            if (a.counterFlick && !b.flickFired && -dy > SOULS_FLICK_DISTANCE && fabs(dx) < -dy) {
                b.flickFired = YES;
                [self pulseFlags:0 rt:YES after:0 hold:0.12];
                [self strongHaptic];
            } else if (a.counterFlick && b.flickFired && -dy < SOULS_FLICK_DISTANCE / 2) {
                b.flickFired = NO; // back down, ready for another counter
            }
            break;
        }
    }

    if (sprintBefore != _sprintHeld) {
        [self sendButtons];
    } else {
        [_cs updateFinished:_controller];
    }
    return YES;
}

- (BOOL) touchesEnded:(NSSet*)touches {
    if (!_visible) {
        return NO;
    }
    BOOL buttonsChanged = NO;

    for (UITouch* touch in touches) {
        if (touch == _moveTouch) {
            _moveTouch = nil;
            [self endSprint];
            [_cs updateLeftStick:_controller x:0 y:0];
            [_stickBase removeFromSuperlayer];
            [_stickKnob removeFromSuperlayer];
            buttonsChanged = YES;
            continue;
        }

        if (touch == _camTouch) {
            _camTouch = nil;
            if (!_camFromButton && !_camMovedTooFar && touch.timestamp - _camStartTime <= SOULS_TAP_TIME) {
                // Quick tap on the camera area: lock on
                [self pulseFlags:RS_CLK_FLAG rt:NO after:0 hold:0.08];
                [self haptic];
            }
            if (!_camFromButton) {
                continue;
            }
            // fall through: this touch is also holding a Cast button
        }

        if ([_ignoredTouches containsObject:touch]) {
            [_ignoredTouches removeObject:touch];
            continue;
        }

        for (SoulsButton* b in _buttons) {
            if (b.touch == touch) {
                b.touch = nil;
                b.active = nil;
                b.aiming = NO;
                [self restyle:b];
                buttonsChanged = YES;
            }
        }
    }

    if (buttonsChanged) {
        [self sendButtons];
    }
    return YES;
}

- (void) releaseEverything {
    for (SoulsButton* b in _buttons) {
        b.touch = nil;
        b.active = nil;
        b.aiming = NO;
        [self restyle:b];
    }
    _moveTouch = nil;
    _camTouch = nil;
    _sprintHeld = NO;
    _sprintSuppressed = NO;
    _dodgeGeneration++;
    _sprintGeneration++;
    _pulseGeneration++;
    _pulseFlags = 0;
    _pulseRT = 0;
    _camOutX = _camOutY = 0;
    [_displayLink invalidate];
    _displayLink = nil;
    [_ignoredTouches removeAllObjects];
    [_cs updateLeftStick:_controller x:0 y:0];
    [_cs updateRightStick:_controller x:0 y:0];
    [self sendButtons];
}

@end
