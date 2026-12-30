/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "LookupServerAddress.h"

#include <launch/LaunchTask.h>

#include <utility>

using namespace Qt::StringLiterals;

LookupServerAddress::LookupServerAddress(LaunchTask* parent)
    : LaunchStep(parent), m_dnsLookup(new QDnsLookup(this))
{
    connect(m_dnsLookup, &QDnsLookup::finished, this,
            &LookupServerAddress::on_dnsLookupFinished);

    m_dnsLookup->setType(QDnsLookup::SRV);
}

void LookupServerAddress::setLookupAddress(const QString& address)
{
    m_lookupAddress = address;
    m_dnsLookup->setName(u"_minecraft._tcp.%1"_s.arg(address));
}

void LookupServerAddress::setOutputAddressPtr(MinecraftServerTargetPtr output)
{
    m_output = std::move(output);
}

bool LookupServerAddress::abort()
{
    if (isFinished())
    {
        return true;
    }
    disconnect(m_dnsLookup, &QDnsLookup::finished, this,
               &LookupServerAddress::on_dnsLookupFinished);
    m_dnsLookup->abort();
    emitFailed(u"Aborted"_s);
    return true;
}

void LookupServerAddress::executeTask()
{
    if (m_parent && m_parent->instance() &&
        m_parent->instance()->supportsQuickPlay())
    {
        emitSucceeded();
        return;
    }
    m_dnsLookup->lookup();
}

void LookupServerAddress::on_dnsLookupFinished()
{
    if (isFinished() ||
        m_dnsLookup->error() == QDnsLookup::OperationCancelledError)
    {
        // Aborted
        return;
    }

    if (m_dnsLookup->error() != QDnsLookup::NoError)
    {
        Q_EMIT logLine(u"Failed to resolve server address (this is NOT an "
                             "error!) %1: %2\n"_s
                         .arg(m_dnsLookup->name(), m_dnsLookup->errorString()),
                     MessageLevel::Launcher);
        resolve(m_lookupAddress,
                25565);  // Technically the task failed, however, we don't abort
                         // the launch and leave it up to minecraft to fail (or
                         // maybe not) when connecting
        return;
    }

    const auto records = m_dnsLookup->serviceRecords();
    if (records.empty())
    {
        Q_EMIT logLine(
            u"Failed to resolve server address %1: the DNS lookup "
                    "succeeded, but no records were returned.\n"_s
                .arg(m_dnsLookup->name()),
            MessageLevel::Warning);
        resolve(m_lookupAddress,
                25565);  // Technically the task failed, however, we don't abort
                         // the launch and leave it up to minecraft to fail (or
                         // maybe not) when connecting
        return;
    }

    const auto& first_record = records.at(0);
    const quint16 port = first_record.port();

    Q_EMIT logLine(u"Resolved server address %1 to %2 with port %3\n"_s
                     .arg(m_dnsLookup->name(), first_record.target(),
                          QString::number(port)),
                 MessageLevel::Launcher);
    resolve(first_record.target(), port);
}

void LookupServerAddress::resolve(const QString& address, quint16 port)
{
    m_output->address = address;
    m_output->port = port;

    emitSucceeded();
}

#include "moc_LookupServerAddress.cpp"
