// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#import <AppKit/AppKit.h>
#include <wd_ui.hpp>
#include <QAction>
#include <QMenu>

@interface WDBrightnessView : NSView
@end

@interface WDBrightnessSlider : NSSlider
@property(nonatomic,readonly) BOOL trackingBrightness;
- (void)beginAdjustment;
- (void)endAdjustment;
@end

@interface WDBrightnessRow : WDBrightnessView
@property(nonatomic,copy) NSString* role;
@property(nonatomic,copy) NSString* screen;
@property(nonatomic,strong) WDBrightnessSlider* slider;
@property(nonatomic,strong) NSTextField* value;
@property(nonatomic,strong) NSTextField* name;
@property(nonatomic,strong) NSImageView* dim;
@property(nonatomic,strong) NSImageView* bright;
@end

@interface WDBrightnessPopover : NSObject <NSPopoverDelegate>
@property(nonatomic,strong) NSStatusItem* status;
@property(nonatomic,strong) NSPopover* popover;
@property(nonatomic,strong) NSScrollView* scroll;
@property(nonatomic,strong) WDBrightnessView* content;
@property(nonatomic,strong) NSTextField* message;
@property(nonatomic,strong) NSButton* connection;
@property(nonatomic,strong) NSButton* settings;
@property(nonatomic,strong) NSBox* divider;
@property(nonatomic,strong) NSMutableArray<WDBrightnessRow*>* rows;
@property(nonatomic,assign) wd::ui::Panel* panel;
@property(nonatomic,assign) QMenu* menu;
@property(nonatomic,assign) QAction* settingsAction;
@property(nonatomic,assign) QAction* connectionAction;
- (instancetype)initWithStatusItem:(BOOL)useItem;
- (void)configureButton:(NSButton*)button;
- (void)refreshButton:(NSButton*)button;
- (void)activateForEvent:(NSEvent*)event;
- (BOOL)more:(id)sender;
- (void)refresh;
- (BOOL)present;
- (void)handleMouseDownInWindow:(NSWindow*)window;
- (void)shutdown;
@end
