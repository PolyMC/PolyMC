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

#include <QString>
#include <QTest>

#include <memory>
#include <utility>

#include <pmc/Result.h>

using namespace Qt::StringLiterals;

namespace
{

enum class MathError
{
    Negative,
    Zero
};

constexpr Expected<int, MathError> positiveOnly(int value)
{
    if (value < 0)
    {
        return Unexpected(MathError::Negative);
    }
    if (value == 0)
    {
        return Unexpected(MathError::Zero);
    }
    return value;
}

constexpr Expected<void, MathError> requirePositive(int value)
{
    PTRY(positiveOnly(value));
    return {};
}

constexpr Expected<int, MathError> sumChecked(int lhs, int rhs)
{
    PTRY(requirePositive(lhs));
    int out = 0;
    PTRY_ASSIGN(out, positiveOnly(lhs));
    PTRY_VAR(const int second, positiveOnly(rhs));
    return out + second;
}

static_assert(sumChecked(3, 4).hasValue());
static_assert(sumChecked(3, 4).value() == 7);
static_assert(!sumChecked(-1, 4).hasValue());
static_assert(sumChecked(-1, 4).error() == MathError::Negative);
static_assert(!sumChecked(3, 0).hasValue());
static_assert(sumChecked(3, 0).error() == MathError::Zero);

Result<std::unique_ptr<int>> makeUniqueValue(int value)
{
    if (value < 0)
    {
        return Unexpected(u"negative"_s);
    }
    return std::make_unique<int>(value);
}

Result<QString> makeCommaResult(int lhs, int rhs)
{
    if (lhs < 0 || rhs < 0)
    {
        return Unexpected(u"bad pair"_s);
    }
    return u"%1,%2"_s.arg(lhs).arg(rhs);
}

Result<> voidStep(bool ok)
{
    if (!ok)
    {
        return Unexpected(u"void failed"_s);
    }
    return {};
}

Result<int> runMoveOnlyPipeline(int first, int second, bool stepok)
{
    PTRY(voidStep(stepok));

    std::unique_ptr<int> slot;
    PTRY_ASSIGN(slot, makeUniqueValue(first));

    PTRY_VAR(auto extra, makeUniqueValue(second));
    PTRY_VAR(const auto& text, makeCommaResult(*slot, *extra));
    return *slot + *extra + static_cast<int>(text.size());
}

Result<> propagateExplicitTakeError(bool ok)
{
    auto res = makeUniqueValue(ok ? 5 : -1);
    if (!res)
    {
        return res.takeError();
    }
    return {};
}

}  // namespace

class ResultTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void takeErrorAndPtryMacros()
    {
        const auto ok = runMoveOnlyPipeline(10, 20, true);
        QVERIFY(ok.hasValue());
        // "10,20" has length 5 -> 10 + 20 + 5 = 35
        QCOMPARE(ok.value(), 35);

        const auto fail_void = runMoveOnlyPipeline(10, 20, false);
        QVERIFY(!fail_void.hasValue());
        QCOMPARE(fail_void.error(), u"void failed"_s);

        const auto fail_assign = runMoveOnlyPipeline(-1, 20, true);
        QVERIFY(!fail_assign.hasValue());
        QCOMPARE(fail_assign.error(), u"negative"_s);

        const auto fail_var = runMoveOnlyPipeline(10, -2, true);
        QVERIFY(!fail_var.hasValue());
        QCOMPARE(fail_var.error(), u"negative"_s);

        const auto explicit_ok = propagateExplicitTakeError(true);
        QVERIFY(explicit_ok.hasValue());
        const auto explicit_fail = propagateExplicitTakeError(false);
        QVERIFY(!explicit_fail.hasValue());
        QCOMPARE(explicit_fail.error(), u"negative"_s);

        // Rvalue takeError() on both value and void Expected
        auto err_val = makeUniqueValue(-5).takeError();
        QCOMPARE(err_val.error(), u"negative"_s);
        auto err_void = voidStep(false).takeError();
        QCOMPARE(err_void.error(), u"void failed"_s);
    }
};

QTEST_GUILESS_MAIN(ResultTest)

#include "Result_test.moc"
