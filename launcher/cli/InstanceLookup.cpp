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

#include "cli/InstanceLookup.h"

#include "InstanceList.h"
#include "cli/Output.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace InstanceLookupDetail
{

bool hasControlChars(QStringView text) noexcept
{
    for (const QChar ch : text)
    {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f)
        {
            return true;
        }
    }
    return false;
}

}  // namespace InstanceLookupDetail

Expected<InstancePtr, InstanceLookupError> resolveInstance(
    const InstanceList* list, QStringView id_or_name)
{
    if (!list)
    {
        return Unexpected(InstanceLookupError{
            ExitCode::GeneralFailure, u"Instance list is unavailable."_s, {}});
    }

    constexpr QLatin1StringView k_id_prefix("id:");
    const bool exact_id_only = id_or_name.startsWith(k_id_prefix);
    const QStringView effective =
        exact_id_only ? id_or_name.sliced(k_id_prefix.size()) : id_or_name;

    if (effective.trimmed().isEmpty() ||
        InstanceLookupDetail::hasControlChars(id_or_name))
    {
        return Unexpected(InstanceLookupError{
            ExitCode::UsageError,
            u"Instance identifier must not be empty or contain control "
            "characters."_s,
            {}});
    }

    const QString query = effective.toString();
    QList<InstancePtr> matches;
    QStringList matching_ids;
    for (int i = 0; i < list->count(); ++i)
    {
        const InstancePtr instance = list->at(i);
        if (!instance)
        {
            continue;
        }
        if (instance->id() == query ||
            (!exact_id_only && instance->name() == query))
        {
            matches.append(instance);
            matching_ids.append(instance->id());
        }
    }

    if (matches.size() == 1)
    {
        return matches.first();
    }
    if (matches.size() > 1)
    {
        matching_ids.sort(Qt::CaseInsensitive);
        return Unexpected(InstanceLookupError{
            ExitCode::UsageError,
            u"Instance '%1' is ambiguous; matching IDs: %2 "
            "(use 'id:<ID>' to select by ID)."_s.arg(
                query, matching_ids.join(u", "_s)),
            std::move(matching_ids)});
    }

    return Unexpected(InstanceLookupError{
        ExitCode::NotFound,
        u"Instance '%1' not found."_s.arg(id_or_name.toString()), {}});
}

InstancePtr resolveInstanceOrWriteError(const InstanceList* list,
                                        QStringView id_or_name, Output& output,
                                        ExitCode& error_code)
{
    const auto lookup = resolveInstance(list, id_or_name);
    if (lookup)
    {
        return lookup.value();
    }
    QJsonObject details;
    if (!lookup.error().m_matching_ids.isEmpty())
    {
        details.insert(
            u"matchingIds"_s,
            QJsonArray::fromStringList(lookup.error().m_matching_ids));
    }
    error_code = lookup.error().m_code;
    output.writeError(error_code, lookup.error().m_message, details);
    return nullptr;
}

}  // namespace Cli
