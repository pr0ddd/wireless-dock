// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#import <AppKit/AppKit.h>
#include <wd_ui.hpp>
#include <QAction>
#include <QMenu>

@interface WDBrightnessView : NSView
@end

@interface WDBrightnessRow : WDBrightnessView
@property(nonatomic,copy) NSString* role;
@property(nonatomic,copy) NSString* screen;
@property(nonatomic,strong) NSSlider* slider;
@property(nonatomic,strong) NSTextField* value;
@property(nonatomic,strong) NSTextField* name;
@property(nonatomic) NSInteger confirmed;
@property(nonatomic) BOOL pending;
@property(nonatomic) NSUInteger revision;
@end

@interface WDBrightnessPopover : NSObject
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
- (void)refresh;
- (void)present;
- (void)shutdown;
@end
