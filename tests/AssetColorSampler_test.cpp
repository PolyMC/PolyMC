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
#include <QImage>
#include <QPalette>
#include <QTemporaryDir>
#include <QTest>

#include <MinMax.h>
#include <ui/themes/AssetColorSampler.h>
#include <ui/themes/Theme.h>
#include <ui/themes/ThemeUtils.h>

#include <cmath>

using namespace Qt::StringLiterals;

namespace
{
QImage makeSolidImage(int width, int height, const QColor& color)
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

int circularHueDelta(int first, int second)
{
    const int diff = std::abs(first - second);
    const int wrapped = 360 - diff;
    return PMC_MIN(diff, wrapped);
}
}  // namespace

class AssetColorSamplerTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void init()
    {
        AssetColorSampler::clearCache();
    }

    void testNeutralAndTransparentRejection()
    {
        QVERIFY(!AssetColorSampler::extractDominantColor(QImage()).isValid());

        const QImage transparent =
            makeSolidImage(32, 32, QColor(220, 40, 40, 20));
        QVERIFY(!AssetColorSampler::extractDominantColor(transparent).isValid());

        const QImage gray = makeSolidImage(32, 32, QColor(128, 128, 128));
        QVERIFY(!AssetColorSampler::extractDominantColor(gray).isValid());

        const QImage near_black = makeSolidImage(32, 32, QColor(10, 12, 14));
        QVERIFY(!AssetColorSampler::extractDominantColor(near_black).isValid());

        const QImage near_white =
            makeSolidImage(32, 32, QColor(250, 252, 250));
        QVERIFY(!AssetColorSampler::extractDominantColor(near_white).isValid());

        // Low-chroma earthy stone/tan tones should be rejected rather than
        // producing muddy khaki accents.
        const QImage muddy_tan = makeSolidImage(32, 32, QColor(140, 124, 98));
        QVERIFY(!AssetColorSampler::extractDominantColor(muddy_tan).isValid());

        const QImage stone_brown = makeSolidImage(32, 32, QColor(112, 100, 82));
        QVERIFY(
            !AssetColorSampler::extractDominantColor(stone_brown).isValid());

        // Almost entirely neutral gray with only a 1-pixel colored speck should
        // still be rejected as neutral.
        QImage mostly_neutral = makeSolidImage(24, 24, QColor(120, 120, 120));
        mostly_neutral.setPixelColor(0, 0, QColor(255, 0, 0));
        QVERIFY(
            !AssetColorSampler::extractDominantColor(mostly_neutral).isValid());
    }

    void testDominantHueExtraction()
    {
        // Large emerald-green icon with transparent border & dark outline
        QImage emerald(128, 128, QImage::Format_ARGB32);
        emerald.fill(Qt::transparent);
        for (int y = 16; y < 112; ++y)
        {
            for (int x = 16; x < 112; ++x)
            {
                const bool border = x < 24 || x >= 104 || y < 24 || y >= 104;
                emerald.setPixelColor(
                    x, y, border ? QColor(25, 25, 25) : QColor(42, 185, 92));
            }
        }
        const QColor emerald_color =
            AssetColorSampler::extractDominantColor(emerald);
        QVERIFY(emerald_color.isValid());
        QVERIFY(circularHueDelta(emerald_color.hslHue(),
                                 QColor(42, 185, 92).hslHue()) <= 25);

        // Dominant blue with smaller warm accent
        QImage mixed(64, 64, QImage::Format_ARGB32);
        mixed.fill(QColor(45, 118, 225));
        for (int y = 0; y < 12; ++y)
        {
            for (int x = 0; x < 12; ++x)
            {
                mixed.setPixelColor(x, y, QColor(235, 160, 30));
            }
        }
        const QColor mixed_color =
            AssetColorSampler::extractDominantColor(mixed);
        QVERIFY(mixed_color.isValid());
        QVERIFY(circularHueDelta(mixed_color.hslHue(),
                                 QColor(45, 118, 225).hslHue()) <= 25);
    }

    void testPaletteTuningAndWcagContrast()
    {
        const Theme dark = Theme::dark();
        const Theme bright = Theme::bright();
        const QPalette dark_pal = dark.colorScheme();
        const QPalette bright_pal = bright.colorScheme();

        // Fallback on invalid (neutral) color
        const auto dark_fallback =
            AssetColorSampler::tuneForPalette(QColor(), dark_pal);
        QVERIFY(!dark_fallback.m_valid);
        QCOMPARE(dark_fallback.m_accent,
                 ThemeUtils::paletteAccentColor(dark_pal));

        // Neon, dark, and bright raw inputs should all clamp cleanly and hit
        // WCAG >= 4.5 contrast on both Dark and Bright palettes.
        const QList<QColor> samples = {
            QColor(255, 0, 220),   QColor(0, 255, 90),
            QColor(255, 240, 20),  QColor(25, 45, 180),
            QColor(220, 60, 30),   QColor(30, 175, 210),
        };

        for (const QColor& raw : samples)
        {
            const auto dark_tuned =
                AssetColorSampler::tuneForPalette(raw, dark_pal);
            QVERIFY(dark_tuned.m_valid);
            QVERIFY(dark_tuned.m_accent.isValid());
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_tuned.m_highlighted_text, dark_tuned.m_accent) >=
                    4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_tuned.m_link, dark_pal.color(QPalette::Base)) >=
                    4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        dark_tuned.m_link, dark_pal.color(QPalette::Window)) >=
                    4.5);

            const auto bright_tuned =
                AssetColorSampler::tuneForPalette(raw, bright_pal);
            QVERIFY(bright_tuned.m_valid);
            QVERIFY(bright_tuned.m_accent.isValid());
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_tuned.m_highlighted_text,
                        bright_tuned.m_accent) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_tuned.m_link,
                        bright_pal.color(QPalette::Base)) >= 4.5);
            QVERIFY(ThemeUtils::wcagContrastRatio(
                        bright_tuned.m_link,
                        bright_pal.color(QPalette::Window)) >= 4.5);
        }
    }

    void testCachingAndInvalidation()
    {
        const QColor red_color(210, 50, 50);
        const QColor blue_color(50, 100, 220);
        const QImage red = makeSolidImage(16, 16, red_color);
        const QImage blue = makeSolidImage(16, 16, blue_color);

        const QColor first =
            AssetColorSampler::cachedColorForImage(u"test:slot"_s, red);
        QVERIFY(first.isValid());

        // Same key returns cached color even if passed a different image
        const QColor second =
            AssetColorSampler::cachedColorForImage(u"test:slot"_s, blue);
        QCOMPARE(second, first);

        // After invalidation, new image is sampled
        AssetColorSampler::invalidate(u"test:slot"_s);
        const QColor third =
            AssetColorSampler::cachedColorForImage(u"test:slot"_s, blue);
        QVERIFY(third.isValid());
        QVERIFY(circularHueDelta(third.hslHue(), blue_color.hslHue()) <= 25);

        // File sampling caches disk assets too
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString file_path = temp.filePath(u"world_icon.png"_s);
        QVERIFY(red.save(file_path, "PNG"));
        const QColor from_file = AssetColorSampler::cachedColorForFile(
            u"file:world"_s, file_path);
        QVERIFY(from_file.isValid());
        QVERIFY(circularHueDelta(from_file.hslHue(), red_color.hslHue()) <= 25);
    }
};

QTEST_GUILESS_MAIN(AssetColorSamplerTest)

#include "AssetColorSampler_test.moc"
