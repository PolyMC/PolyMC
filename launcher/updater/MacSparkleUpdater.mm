// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Kenneth Chew <kenneth.c0@protonmail.com>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "MacSparkleUpdater.h"

#include "Application.h"
#include "settings/SettingsObject.h"

#include <QStringList>

#include <Cocoa/Cocoa.h>
#include <Sparkle/Sparkle.h>

using namespace Qt::StringLiterals;

@interface UpdaterObserver : NSObject

@property(nonatomic, readonly) SPUUpdater *updater;

/// A callback to run when the state of `canCheckForUpdates` for the `updater` changes.
@property(nonatomic, copy) void (^callback)(bool);

- (id)initWithUpdater:(SPUUpdater *)updater;

@end

@implementation UpdaterObserver

- (id)initWithUpdater:(SPUUpdater *)updater
{
    self = [super init];
    if (self)
    {
        _updater = updater;
        [self addObserver:self
               forKeyPath:@"updater.canCheckForUpdates"
                  options:NSKeyValueObservingOptionNew
                  context:nil];
    }

    return self;
}

- (void)dealloc
{
    [_callback release];
    [super dealloc];
}

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id> *)change
                       context:(void *)context
{
    if ([keyPath isEqualToString:@"updater.canCheckForUpdates"])
    {
        bool canCheck = [change[NSKeyValueChangeNewKey] boolValue];
        if (self.callback)
        {
            self.callback(canCheck);
        }
    }
    else
    {
        [super observeValueForKeyPath:keyPath
                             ofObject:object
                               change:change
                              context:context];
    }
}

@end

@interface UpdaterDelegate : NSObject <SPUUpdaterDelegate>

@property(nonatomic, copy) NSSet<NSString *> *allowedChannels;

@end

@implementation UpdaterDelegate

- (void)dealloc
{
    [_allowedChannels release];
    [super dealloc];
}

- (NSSet<NSString *> *)allowedChannelsForUpdater:(SPUUpdater *)updater
{
    return _allowedChannels;
}

@end

class MacSparkleUpdater::Private
{
public:
    SPUStandardUpdaterController *updaterController;
    UpdaterObserver *updaterObserver;
    UpdaterDelegate *updaterDelegate;
};

MacSparkleUpdater::MacSparkleUpdater()
    : priv(std::make_unique<MacSparkleUpdater::Private>())
{
    @autoreleasepool
    {
        // Delegate is used for setting/getting allowed update channels.
        priv->updaterDelegate = [[UpdaterDelegate alloc] init];

        // Load configured channels onto the delegate before starting Sparkle.
        loadChannelsFromSettings();

        // Controller is the interface for actually doing the updates.
        priv->updaterController =
            [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES
                                                          updaterDelegate:priv->updaterDelegate
                                                       userDriverDelegate:nil];

        priv->updaterObserver =
            [[UpdaterObserver alloc] initWithUpdater:priv->updaterController.updater];
        // Use KVO to run a callback that emits a Qt signal when `canCheckForUpdates` changes, so the UI
        // can respond accordingly.
        priv->updaterObserver.callback = ^(bool allowed) {
            Q_EMIT canCheckForUpdatesChanged(allowed);
        };
    }
}

MacSparkleUpdater::~MacSparkleUpdater()
{
    @autoreleasepool
    {
        [priv->updaterObserver removeObserver:priv->updaterObserver
                                   forKeyPath:@"updater.canCheckForUpdates"];

        [priv->updaterController release];
        [priv->updaterObserver release];
        [priv->updaterDelegate release];
    }
}

void MacSparkleUpdater::checkForUpdates()
{
    [priv->updaterController checkForUpdates:nil];
}

bool MacSparkleUpdater::getAutomaticallyChecksForUpdates()
{
    return priv->updaterController.updater.automaticallyChecksForUpdates;
}

double MacSparkleUpdater::getUpdateCheckInterval()
{
    return priv->updaterController.updater.updateCheckInterval;
}

QSet<QString> MacSparkleUpdater::getAllowedChannels()
{
    // Convert NSSet<NSString> -> QSet<QString>
    __block QSet<QString> channels;
    [priv->updaterDelegate.allowedChannels
        enumerateObjectsUsingBlock:^(NSString *channel, BOOL *stop) {
            channels.insert(QString::fromNSString(channel));
        }];
    return channels;
}

bool MacSparkleUpdater::getBetaAllowed()
{
    return getAllowedChannels().contains(u"beta"_s);
}

void MacSparkleUpdater::setAutomaticallyChecksForUpdates(bool check)
{
    priv->updaterController.updater.automaticallyChecksForUpdates =
        check ? YES : NO;  // make clang-tidy happy
}

void MacSparkleUpdater::setUpdateCheckInterval(double seconds)
{
    priv->updaterController.updater.updateCheckInterval = seconds;
}

void MacSparkleUpdater::clearAllowedChannels()
{
    priv->updaterDelegate.allowedChannels = [NSSet set];
    APPLICATION->settings()->set(u"UpdateChannel"_s, QString());
}

void MacSparkleUpdater::setAllowedChannel(const QString &channel)
{
    if (channel.isEmpty())
    {
        clearAllowedChannels();
        return;
    }

    NSSet<NSString *> *ns_channels = [NSSet setWithObject:channel.toNSString()];
    priv->updaterDelegate.allowedChannels = ns_channels;
    APPLICATION->settings()->set(u"UpdateChannel"_s, channel);
}

void MacSparkleUpdater::setAllowedChannels(const QSet<QString> &channels)
{
    if (channels.isEmpty())
    {
        clearAllowedChannels();
        return;
    }

    QString channels_config;
    // Convert QSet<QString> -> NSSet<NSString>
    NSMutableSet<NSString *> *ns_channels =
        [NSMutableSet setWithCapacity:channels.count()];
    for (const QString& channel : channels)
    {
        [ns_channels addObject:channel.toNSString()];
        channels_config += channel + u' ';
    }

    priv->updaterDelegate.allowedChannels = ns_channels;
    APPLICATION->settings()->set(u"UpdateChannel"_s, channels_config.trimmed());
}

void MacSparkleUpdater::setBetaAllowed(bool allowed)
{
    if (allowed)
    {
        setAllowedChannel(u"beta"_s);
    }
    else
    {
        clearAllowedChannels();
    }
}

void MacSparkleUpdater::loadChannelsFromSettings()
{
    const QStringList channel_list =
        APPLICATION->settings()->get(u"UpdateChannel"_s).toString().split(
            u' ', Qt::SkipEmptyParts);
    const QSet<QString> channels(channel_list.begin(), channel_list.end());
    setAllowedChannels(channels);
}
