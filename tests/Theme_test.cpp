// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPalette>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <icons/ThemedIconEngine.h>
#include <ui/themes/Theme.h>
#include <ui/themes/ThemeUtils.h>

using namespace Qt::StringLiterals;

class ThemeTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testBuiltinPalettes()
    {
        const Theme dark = Theme::dark();
        const QPalette dark_palette = dark.colorScheme();
        QVERIFY(ThemeUtils::isDarkPalette(dark_palette));
        QCOMPARE(dark.themeColorScheme(), Qt::ColorScheme::Dark);
        QVERIFY(dark_palette.isBrushSet(QPalette::Active,
                                        QPalette::PlaceholderText));
        QVERIFY(ThemeUtils::wcagContrastRatio(
                    dark_palette.color(QPalette::PlaceholderText),
                    dark_palette.color(QPalette::Base)) >= 4.5);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        QCOMPARE(dark_palette.color(QPalette::Active, QPalette::Accent),
                 dark_palette.color(QPalette::Active, QPalette::Highlight));
        QCOMPARE(dark_palette.color(QPalette::Disabled, QPalette::Accent),
                 dark_palette.color(QPalette::Disabled, QPalette::Highlight));
#endif

        const Theme bright = Theme::bright();
        const QPalette bright_palette = bright.colorScheme();
        QVERIFY(!ThemeUtils::isDarkPalette(bright_palette));
        QCOMPARE(bright.themeColorScheme(), Qt::ColorScheme::Light);
        QVERIFY(bright_palette.isBrushSet(QPalette::Active,
                                          QPalette::PlaceholderText));
        QVERIFY(ThemeUtils::wcagContrastRatio(
                    bright_palette.color(QPalette::PlaceholderText),
                    bright_palette.color(QPalette::Base)) >= 4.5);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        QCOMPARE(bright_palette.color(QPalette::Active, QPalette::Accent),
                 bright_palette.color(QPalette::Active, QPalette::Highlight));
        QCOMPARE(bright_palette.color(QPalette::Disabled, QPalette::Accent),
                 bright_palette.color(QPalette::Disabled, QPalette::Highlight));
#endif

        const Theme oled_native = Theme::oled(Theme::OledVariant::Native);
        const QPalette oled_native_palette = oled_native.colorScheme();
        QCOMPARE(oled_native.id(), u"oled"_s);
        QCOMPARE(oled_native.themeColorScheme(), Qt::ColorScheme::Dark);
        QVERIFY(ThemeUtils::isDarkPalette(oled_native_palette));
        QCOMPARE(oled_native_palette.color(QPalette::Window), QColor(0, 0, 0));
        QCOMPARE(oled_native_palette.color(QPalette::Base), QColor(0, 0, 0));
        QCOMPARE(oled_native.windowCaptionColor(), QColor(0, 0, 0));
        QVERIFY(ThemeUtils::wcagContrastRatio(
                    oled_native_palette.color(QPalette::PlaceholderText),
                    oled_native_palette.color(QPalette::Base)) >= 4.5);
        QVERIFY(ThemeUtils::wcagContrastRatio(
                    oled_native_palette.color(QPalette::Link),
                    oled_native_palette.color(QPalette::Base)) >= 4.5);
        if (oled_native.usesNativeWin11Style())
        {
            QVERIFY(!oled_native_palette.isBrushSet(QPalette::Active,
                                                    QPalette::Button));
            QVERIFY(!oled_native_palette.isBrushSet(QPalette::Active,
                                                    QPalette::ButtonText));
        }

        const Theme oled_fusion = Theme::oled(Theme::OledVariant::Fusion);
        const QPalette oled_fusion_palette = oled_fusion.colorScheme();
        QCOMPARE(oled_fusion.id(), u"oled_fusion"_s);
        QCOMPARE(oled_fusion.qtTheme(), u"Fusion"_s);
        QCOMPARE(oled_fusion.themeColorScheme(), Qt::ColorScheme::Dark);
        QVERIFY(ThemeUtils::isDarkPalette(oled_fusion_palette));
        QCOMPARE(oled_fusion_palette.color(QPalette::Window), QColor(0, 0, 0));
        QCOMPARE(oled_fusion_palette.color(QPalette::Base), QColor(0, 0, 0));
        QVERIFY(oled_fusion_palette.isBrushSet(QPalette::Active,
                                               QPalette::Button));
        QVERIFY(oled_fusion_palette.color(QPalette::Button) != QColor(0, 0, 0));
    }

    void testAccentAndContrastHelpers()
    {
        const Theme dark = Theme::dark();
        const Theme bright = Theme::bright();

        const QList<QColor> accents = {
            QColor(0x28, 0x78, 0xF0), QColor(0xE0, 0x38, 0x38),
            QColor(0x91, 0xCD, 0x5C), QColor(0xF5, 0xB8, 0x20),
            QColor(0x88, 0x44, 0xCC), QColor(0x18, 0x30, 0x58),
        };

        for (const QColor& accent : accents)
        {
            QPalette dark_palette = dark.colorScheme();
            ThemeUtils::applyAccentToPalette(dark_palette, accent,
                                             dark.fadeAmount(),
                                             dark.fadeColor());
            QCOMPARE(dark_palette.color(QPalette::Active, QPalette::Highlight),
                     accent);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
            QCOMPARE(dark_palette.color(QPalette::Active, QPalette::Accent),
                     accent);
#endif
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_palette.color(QPalette::HighlightedText),
                        accent) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_palette.color(QPalette::Link),
                        dark_palette.color(QPalette::Base)) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_palette.color(QPalette::Link),
                        dark_palette.color(QPalette::Window)) >= 4.5);

            QPalette bright_palette = bright.colorScheme();
            ThemeUtils::applyAccentToPalette(bright_palette, accent,
                                             bright.fadeAmount(),
                                             bright.fadeColor());
            QCOMPARE(
                bright_palette.color(QPalette::Active, QPalette::Highlight),
                accent);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
            QCOMPARE(bright_palette.color(QPalette::Active, QPalette::Accent),
                     accent);
#endif
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_palette.color(QPalette::HighlightedText),
                        accent) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_palette.color(QPalette::Link),
                        bright_palette.color(QPalette::Base)) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_palette.color(QPalette::Link),
                        bright_palette.color(QPalette::Window)) >= 4.5);
        }
    }

    void testCustomThemeAccentAndPlaceholder()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString old_cwd = QDir::currentPath();
        QVERIFY(QDir::setCurrent(temp.path()));

        const QString theme_dir =
            FS::pathCombine(temp.path(), u"themes"_s, u"custom_test"_s);
        QVERIFY(FS::ensureFolderPathExists(theme_dir));
        const QString json_path = FS::pathCombine(theme_dir, u"theme.json"_s);

        // Legacy theme.json omitting Accent and PlaceholderText should derive
        // both cleanly from Highlight and Text/Base.
        const QByteArray legacy_json = R"({
            "name": "LegacyCustom",
            "widgets": "Fusion",
            "colors": {
                "Window": "#f8f8f8",
                "WindowText": "#181818",
                "Base": "#ffffff",
                "AlternateBase": "#efefef",
                "ToolTipBase": "#181818",
                "ToolTipText": "#ffffff",
                "Text": "#181818",
                "Button": "#f0f0f0",
                "ButtonText": "#181818",
                "BrightText": "#ff0000",
                "Link": "#1c6fa8",
                "Highlight": "#3b82f6",
                "HighlightedText": "#ffffff",
                "fadeColor": "#f8f8f8",
                "fadeAmount": 0.5
            }
        })";
        QVERIFY(FS::writeFile(json_path, legacy_json));

        const Theme base_dark = Theme::dark();
        const Theme loaded = Theme::loadCustom(base_dark, u"custom_test"_s);
        const QPalette loaded_palette = loaded.colorScheme();
        QCOMPARE(loaded.name(), u"LegacyCustom"_s);
        QCOMPARE(loaded.themeColorScheme(), Qt::ColorScheme::Light);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        QCOMPARE(loaded_palette.color(QPalette::Active, QPalette::Accent),
                 QColor(u"#3b82f6"_s));
#endif
        // PlaceholderText should be derived from the light Text/Base, not left
        // as DarkTheme's placeholder color.
        QVERIFY(loaded_palette.color(QPalette::PlaceholderText).lightness() <
                160);

        QVERIFY(QDir::setCurrent(old_cwd));
    }

    void testCrispPixelArtUpscaling()
    {
        // 16x16 pixel-art checkerboard should upscale cleanly with hard edges
        // (nearest-neighbor), producing only pure black/white pixels.
        QImage pixel_art(16, 16, QImage::Format_ARGB32);
        for (int y = 0; y < 16; ++y)
        {
            for (int x = 0; x < 16; ++x)
            {
                pixel_art.setPixelColor(
                    x, y, ((x + y) % 2 == 0) ? Qt::white : Qt::black);
            }
        }

        const QImage upscaled =
            ThemeUtils::scaleCrispIconImage(pixel_art, QSize(48, 48));
        QCOMPARE(upscaled.size(), QSize(48, 48));
        for (int y = 0; y < upscaled.height(); ++y)
        {
            for (int x = 0; x < upscaled.width(); ++x)
            {
                const QColor pixel = upscaled.pixelColor(x, y);
                QVERIFY(pixel == Qt::white || pixel == Qt::black);
            }
        }
    }

    void testAdaptiveIconTinting()
    {
        // Two-tone dark monochrome icon (#000000 primary + #666666 secondary +
        // transparent background) should adapt cleanly to both light and dark
        // target foregrounds while preserving alpha hierarchy.
        QImage mono(4, 2, QImage::Format_RGBA8888);
        mono.fill(Qt::transparent);
        mono.setPixelColor(0, 0, QColor(0, 0, 0, 255));
        mono.setPixelColor(1, 0, QColor(0x66, 0x66, 0x66, 255));

        const QColor light_fg(245, 245, 245);
        const QImage for_dark_ui =
            ThemedIconEngine::tintMonochromeImage(mono, light_fg, false);
        QCOMPARE(for_dark_ui.pixelColor(2, 0).alpha(), 0);
        QCOMPARE(for_dark_ui.pixelColor(0, 0).red(), 245);
        QCOMPARE(for_dark_ui.pixelColor(0, 0).alpha(), 255);
        QVERIFY(for_dark_ui.pixelColor(1, 0).alpha() <
                for_dark_ui.pixelColor(0, 0).alpha());
        QVERIFY(for_dark_ui.pixelColor(1, 0).alpha() > 120);

        // In high-contrast mode, secondary strokes stay full alpha.
        const QImage high_contrast =
            ThemedIconEngine::tintMonochromeImage(mono, light_fg, true);
        QCOMPARE(high_contrast.pixelColor(0, 0).alpha(), 255);
        QCOMPARE(high_contrast.pixelColor(1, 0).alpha(), 255);
    }
};

QTEST_GUILESS_MAIN(ThemeTest)

#include "Theme_test.moc"
