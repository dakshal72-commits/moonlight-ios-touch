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
//  Top:        d-pad, menu, map, crouch and two-hand buttons.
//
//  Xbox mapping (Elden Ring defaults):
//    RB attack, RT heavy, LB guard, LT skill, B dodge/sprint, A jump,
//    X use item, Y interact, R3 lock on, L3 crouch, Start menu, View map,
//    Y+RB two-hand right weapon, d-pad switch spells/items/weapons.
//

typedef NS_ENUM(NSInteger, SoulsTrigger) {
    SoulsTriggerNone,
    SoulsTriggerLeft,
    SoulsTriggerRight,
};

@interface SoulsButton : NSObject
@property (nonatomic) CALayer* layer;
@property (nonatomic) CATextLayer* label;
@property (nonatomic) int flags;
@property (nonatomic) SoulsTrigger trigger;
@property (nonatomic) BOOL twoHandCombo;   // Y first, RB a moment later
@property (nonatomic) BOOL comboRBActive;
@property (nonatomic) CGPoint center;
@property (nonatomic) CGFloat radius;
@property (nonatomic) BOOL primary;
@property (nonatomic, weak) UITouch* touch;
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
static const CGFloat SOULS_CAMERA_FULL_SPEED = 650;    // drag speed (pt/s) for full camera deflection
static const CGFloat SOULS_CAMERA_MIN_OUTPUT = 0.16;   // gets past the game's own stick dead zone
static const CGFloat SOULS_CAMERA_SMOOTHING = 0.45;    // 0 = raw, closer to 1 = smoother
static const NSTimeInterval SOULS_TAP_TIME = 0.22;
static const CGFloat SOULS_TAP_SLOP = 12;

@implementation SoulsTouchControls {
    __weak UIView* _view;
    ControllerSupport* _cs;
    Controller* _controller;
    BOOL _visible;

    NSMutableArray<SoulsButton*>* _buttons;

    // Movement stick
    CALayer* _stickBase;
    CALayer* _stickKnob;
    __weak UITouch* _moveTouch;
    CGPoint _stickOrigin;
    BOOL _sprintHeld;
    NSDate* _sprintStart;
    NSInteger _sprintGeneration;

    // Camera
    __weak UITouch* _camTouch;
    CGPoint _camLast;
    CGPoint _camStart;
    NSTimeInterval _camStartTime;
    CGFloat _camAccX, _camAccY;     // movement since the last frame
    CGFloat _camOutX, _camOutY;     // smoothed stick output, -1..1
    BOOL _camMovedTooFar;
    CADisplayLink* _displayLink;
    BOOL _lockTapHeld;

    // Touches that hit nothing useful; swallowed so they don't move the mouse
    NSMutableSet* _ignoredTouches;

#if !TARGET_OS_TV
    UIImpactFeedbackGenerator* _haptics;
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
#endif

    // Right thumb cluster
    [self addButton:@"Attack\nRB" flags:RB_FLAG trigger:SoulsTriggerNone primary:YES];
    [self addButton:@"Heavy\nRT" flags:0 trigger:SoulsTriggerRight primary:NO];
    [self addButton:@"Dodge\nB" flags:B_FLAG trigger:SoulsTriggerNone primary:YES];
    [self addButton:@"Jump\nA" flags:A_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Item\nX" flags:X_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Use\nY" flags:Y_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Lock\nR3" flags:RS_CLK_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Guard\nLB" flags:LB_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Skill\nLT" flags:0 trigger:SoulsTriggerLeft primary:NO];

    // Top row
    [self addButton:@"Menu" flags:PLAY_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Map" flags:BACK_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"Crouch" flags:LS_CLK_FLAG trigger:SoulsTriggerNone primary:NO];
    SoulsButton* twoHand = [self addButton:@"2-Hand" flags:Y_FLAG trigger:SoulsTriggerNone primary:NO];
    twoHand.twoHandCombo = YES;

    // D-pad (top left)
    [self addButton:@"▲" flags:UP_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"▼" flags:DOWN_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"◀" flags:LEFT_FLAG trigger:SoulsTriggerNone primary:NO];
    [self addButton:@"▶" flags:RIGHT_FLAG trigger:SoulsTriggerNone primary:NO];

    _stickBase = [CALayer layer];
    _stickBase.borderWidth = 2;
    _stickBase.borderColor = [UIColor colorWithWhite:1 alpha:0.45].CGColor;
    _stickBase.backgroundColor = [UIColor colorWithWhite:1 alpha:0.06].CGColor;
    _stickKnob = [CALayer layer];
    _stickKnob.backgroundColor = [UIColor colorWithWhite:1 alpha:0.35].CGColor;

    return self;
}

- (void) dealloc {
    [_displayLink invalidate];
}

- (SoulsButton*) addButton:(NSString*)title flags:(int)flags trigger:(SoulsTrigger)trigger primary:(BOOL)primary {
    SoulsButton* b = [[SoulsButton alloc] init];
    b.flags = flags;
    b.trigger = trigger;
    b.primary = primary;

    b.layer = [CALayer layer];
    b.layer.borderWidth = primary ? 2 : 1.5;
    b.layer.borderColor = [UIColor colorWithWhite:1 alpha:primary ? 0.6 : 0.45].CGColor;

    b.label = [CATextLayer layer];
    b.label.string = title;
    b.label.alignmentMode = kCAAlignmentCenter;
    b.label.foregroundColor = [UIColor colorWithWhite:1 alpha:0.85].CGColor;
    b.label.contentsScale = [UIScreen mainScreen].scale;
    b.label.font = (__bridge CFTypeRef)[UIFont boldSystemFontOfSize:11];
    b.label.fontSize = 11;
    b.label.wrapped = YES;
    [b.layer addSublayer:b.label];

    [self setPressed:NO button:b];
    [_buttons addObject:b];
    return b;
}

- (SoulsButton*) buttonWithTitlePrefix:(NSString*)prefix {
    for (SoulsButton* b in _buttons) {
        if ([(NSString*)b.label.string hasPrefix:prefix]) {
            return b;
        }
    }
    return nil;
}

- (void) setPressed:(BOOL)pressed button:(SoulsButton*)b {
    CGFloat base = b.primary ? 0.14 : 0.09;
    b.layer.backgroundColor = [UIColor colorWithWhite:1 alpha:pressed ? 0.42 : base].CGColor;
}

#pragma mark Layout

- (void) place:(NSString*)prefix at:(CGPoint)p radius:(CGFloat)r {
    SoulsButton* b = [self buttonWithTitlePrefix:prefix];
    b.center = p;
    b.radius = r;
    b.layer.frame = CGRectMake(p.x - r, p.y - r, r * 2, r * 2);
    b.layer.cornerRadius = r;
    CGFloat lines = [(NSString*)b.label.string containsString:@"\n"] ? 2 : 1;
    CGFloat textHeight = 14 * lines;
    b.label.frame = CGRectMake(0, r - textHeight / 2, r * 2, textHeight);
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

    // Right thumb cluster, anchored on the Attack button in the bottom right
    CGPoint c = CGPointMake(right - 58 * s, bottom - 56 * s);
    [self place:@"Attack" at:c radius:46 * s];
    [self place:@"Heavy" at:CGPointMake(c.x, c.y - 108 * s) radius:34 * s];
    [self place:@"Dodge" at:CGPointMake(c.x - 110 * s, c.y + 6 * s) radius:40 * s];
    [self place:@"Jump" at:CGPointMake(c.x - 94 * s, c.y - 88 * s) radius:29 * s];
    [self place:@"Item" at:CGPointMake(c.x - 208 * s, c.y + 22 * s) radius:27 * s];
    [self place:@"Lock" at:CGPointMake(c.x - 172 * s, c.y - 58 * s) radius:26 * s];
    [self place:@"Use" at:CGPointMake(c.x - 158 * s, c.y - 142 * s) radius:27 * s];
    [self place:@"Skill" at:CGPointMake(c.x - 76 * s, c.y - 186 * s) radius:28 * s];
    [self place:@"Guard" at:CGPointMake(c.x, c.y - 206 * s) radius:30 * s];

    // Top row, centered
    CGFloat midX = CGRectGetMidX(bounds);
    CGFloat rowY = top + 22 * s;
    CGFloat small = 21 * s;
    [self place:@"Map" at:CGPointMake(midX - 75 * s, rowY) radius:small];
    [self place:@"Menu" at:CGPointMake(midX - 25 * s, rowY) radius:small];
    [self place:@"Crouch" at:CGPointMake(midX + 25 * s, rowY) radius:small];
    [self place:@"2-Hand" at:CGPointMake(midX + 75 * s, rowY) radius:small];

    // D-pad, top left
    CGPoint d = CGPointMake(left + 62 * s, top + 64 * s);
    CGFloat dr = 19 * s, dd = 36 * s;
    [self place:@"▲" at:CGPointMake(d.x, d.y - dd) radius:dr];
    [self place:@"▼" at:CGPointMake(d.x, d.y + dd) radius:dr];
    [self place:@"◀" at:CGPointMake(d.x - dd, d.y) radius:dr];
    [self place:@"▶" at:CGPointMake(d.x + dd, d.y) radius:dr];

    for (SoulsButton* b in _buttons) {
        if (b.label.fontSize != 11 * s) {
            b.label.fontSize = 11 * s;
        }
    }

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
        // A little extra slop so near-misses still count
        if (dist <= b.radius + 8 && dist < bestDist) {
            best = b;
            bestDist = dist;
        }
    }
    return best;
}

#pragma mark Output

- (void) sendButtons {
    int flags = 0;
    unsigned char lt = 0, rt = 0;
    for (SoulsButton* b in _buttons) {
        if (b.touch == nil) {
            continue;
        }
        flags |= b.flags;
        if (b.twoHandCombo && b.comboRBActive) {
            flags |= RB_FLAG;
        }
        if (b.trigger == SoulsTriggerLeft) lt = 0xFF;
        if (b.trigger == SoulsTriggerRight) rt = 0xFF;
    }
    if (_sprintHeld) {
        flags |= B_FLAG;
    }
    if (_lockTapHeld) {
        flags |= RS_CLK_FLAG;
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

    CGFloat vx = _camAccX / dt, vy = _camAccY / dt;
    _camAccX = 0;
    _camAccY = 0;

    CGFloat tx = vx / SOULS_CAMERA_FULL_SPEED, ty = vy / SOULS_CAMERA_FULL_SPEED;
    CGFloat mag = sqrt(tx * tx + ty * ty);
    if (mag > 0.01) {
        // Lift small movements over the game's dead zone, keep direction
        CGFloat outMag = MIN(1.0, SOULS_CAMERA_MIN_OUTPUT + (1.0 - SOULS_CAMERA_MIN_OUTPUT) * mag);
        tx = tx / mag * outMag;
        ty = ty / mag * outMag;
    } else {
        tx = 0;
        ty = 0;
    }

    _camOutX = _camOutX * SOULS_CAMERA_SMOOTHING + tx * (1 - SOULS_CAMERA_SMOOTHING);
    _camOutY = _camOutY * SOULS_CAMERA_SMOOTHING + ty * (1 - SOULS_CAMERA_SMOOTHING);
    if (fabs(_camOutX) < 0.02) _camOutX = 0;
    if (fabs(_camOutY) < 0.02) _camOutY = 0;

    // Dragging up looks up
    [_cs updateRightStick:_controller x:(short)(0x7FFE * _camOutX) y:(short)(0x7FFE * -_camOutY)];
    [_cs updateFinished:_controller];

    if (_camTouch == nil && _camOutX == 0 && _camOutY == 0) {
        [_displayLink invalidate];
        _displayLink = nil;
    }
}

- (void) lockOnTap {
    _lockTapHeld = YES;
    [self sendButtons];
    [self haptic];
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.08 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) strongSelf = weakSelf;
        if (strongSelf != nil) {
            strongSelf->_lockTapHeld = NO;
            [strongSelf sendButtons];
        }
    });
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
            b.touch = touch;
            [self setPressed:YES button:b];
            [self haptic];
            if (b.twoHandCombo) {
                // Hold Y, then press RB a moment later
                b.comboRBActive = NO;
                __weak typeof(self) weakSelf = self;
                __weak SoulsButton* weakButton = b;
                __weak UITouch* weakTouch = touch;
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(0.06 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                    __strong typeof(weakSelf) strongSelf = weakSelf;
                    SoulsButton* button = weakButton;
                    if (strongSelf != nil && button != nil && button.touch != nil && button.touch == weakTouch) {
                        button.comboRBActive = YES;
                        [strongSelf sendButtons];
                    }
                });
            }
            buttonsChanged = YES;
        } else if (b == nil && _moveTouch == nil && [self isMoveZone:p]) {
            _moveTouch = touch;
            _stickOrigin = p;
            [self updateMoveStick:p];
            [_cs updateFinished:_controller];
        } else if (b == nil && _camTouch == nil && [self isCameraZone:p]) {
            _camTouch = touch;
            _camLast = p;
            _camStart = p;
            _camStartTime = touch.timestamp;
            _camMovedTooFar = NO;
            _camAccX = 0;
            _camAccY = 0;
            [self startDisplayLink];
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
        if (touch == _moveTouch) {
            [self updateMoveStick:p];
        } else if (touch == _camTouch) {
            _camAccX += p.x - _camLast.x;
            _camAccY += p.y - _camLast.y;
            _camLast = p;
            CGFloat dx = p.x - _camStart.x, dy = p.y - _camStart.y;
            if (sqrt(dx * dx + dy * dy) > SOULS_TAP_SLOP) {
                _camMovedTooFar = YES;
            }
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
        } else if (touch == _camTouch) {
            _camTouch = nil;
            if (!_camMovedTooFar && touch.timestamp - _camStartTime <= SOULS_TAP_TIME) {
                [self lockOnTap];
            }
        } else if ([_ignoredTouches containsObject:touch]) {
            [_ignoredTouches removeObject:touch];
        } else {
            for (SoulsButton* b in _buttons) {
                if (b.touch == touch) {
                    b.touch = nil;
                    b.comboRBActive = NO;
                    [self setPressed:NO button:b];
                    buttonsChanged = YES;
                }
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
        b.comboRBActive = NO;
        [self setPressed:NO button:b];
    }
    _moveTouch = nil;
    _camTouch = nil;
    _sprintHeld = NO;
    _sprintGeneration++;
    _lockTapHeld = NO;
    _camOutX = _camOutY = 0;
    [_displayLink invalidate];
    _displayLink = nil;
    [_ignoredTouches removeAllObjects];
    [_cs updateLeftStick:_controller x:0 y:0];
    [_cs updateRightStick:_controller x:0 y:0];
    [self sendButtons];
}

@end
