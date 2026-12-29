// SPDX-License-Identifier: GPL-3.0-only

#include "TransferProgress.h"

#include "MMCStrings.h"
#include "tasks/Task.h"

#include <utility>

namespace
{
constexpr int k_transfer_poll_interval_ms = 50;
constexpr int64_t k_transfer_speed_interval_ms = 250;
}  // namespace

TransferProgressReporter::TransferProgressReporter(Task* target,
                                                   QObject* parent)
    : QObject(parent), m_target(target)
{
    m_timer.setInterval(k_transfer_poll_interval_ms);
    connect(&m_timer, &QTimer::timeout, this,
            &TransferProgressReporter::onTick);
}

void TransferProgressReporter::start(std::shared_ptr<TransferProgress> state,
                                     const QString& prefix)
{
    m_state = std::move(state);
    m_status_prefix = prefix;
    m_last_speed_ms = 0;
    m_last_speed_bytes = 0;
    m_smoothed_speed = 0;
    m_last_status_items = -1;
    m_last_status_bytes = -1;
    m_elapsed.start();
    if (m_state)
    {
        if (!m_status_prefix.isEmpty() && m_target)
        {
            m_target->setStatus(m_status_prefix);
        }
        m_timer.start();
        onTick();
    }
}

void TransferProgressReporter::stop()
{
    if (m_timer.isActive())
    {
        m_timer.stop();
        onTick();
    }
    m_state.reset();
}

void TransferProgressReporter::onTick()
{
    if (!m_target || !m_state)
    {
        return;
    }

    const int64_t done_items =
        m_state->done_items.load(std::memory_order_relaxed);
    const int64_t total_items =
        m_state->total_items.load(std::memory_order_relaxed);
    const int64_t done_bytes =
        m_state->done_bytes.load(std::memory_order_relaxed);
    const int64_t total_bytes =
        m_state->total_bytes.load(std::memory_order_relaxed);
    const int64_t bar_cur =
        m_state->bar_current.load(std::memory_order_relaxed);
    const int64_t bar_tot = m_state->bar_total.load(std::memory_order_relaxed);
    const bool bar_bytes =
        m_state->bar_is_bytes.load(std::memory_order_relaxed);

    const int64_t status_items =
        (bar_tot > 0 && !bar_bytes) ? bar_tot : total_items;
    const int64_t status_bytes =
        (bar_tot > 0 && bar_bytes) ? bar_tot : total_bytes;
    if (!m_status_prefix.isEmpty() && (status_items != m_last_status_items ||
                                       status_bytes != m_last_status_bytes))
    {
        m_last_status_items = status_items;
        m_last_status_bytes = status_bytes;
        QString status = m_status_prefix;
        if (status_items > 0 && status_bytes > 0)
        {
            status =
                status_items == 1
                    ? tr("%1, 1 file, %2 total")
                          .arg(m_status_prefix,
                               Strings::formatByteSize(status_bytes))
                    : tr("%1, %2 files, %3 total")
                          .arg(m_status_prefix,
                               Strings::formatCount(status_items),
                               Strings::formatByteSize(status_bytes));
        }
        else if (status_items > 0)
        {
            status = status_items == 1
                         ? tr("%1, 1 total file").arg(m_status_prefix)
                         : tr("%1, %2 total files")
                               .arg(m_status_prefix,
                                    Strings::formatCount(status_items));
        }
        else if (status_bytes > 0)
        {
            status = tr("%1, %2 total")
                         .arg(m_status_prefix,
                              Strings::formatByteSize(status_bytes));
        }
        m_target->setStatus(status);
    }

    int64_t raw_cur = 0;
    int64_t raw_tot = 0;
    bool bar_shows_bytes = false;
    QString format;
    if (bar_tot > 0)
    {
        raw_cur = bar_cur;
        raw_tot = bar_tot;
        bar_shows_bytes = bar_bytes;
        format = bar_bytes ? Strings::formatByteProgress(raw_cur, raw_tot)
                           : Strings::formatItemProgress(raw_cur, raw_tot);
    }
    else if (total_bytes > 0)
    {
        raw_cur = done_bytes;
        raw_tot = total_bytes;
        bar_shows_bytes = true;
        format = Strings::formatByteProgress(raw_cur, raw_tot);
    }
    else if (total_items > 0)
    {
        raw_cur = done_items;
        raw_tot = total_items;
        format = Strings::formatItemProgress(raw_cur, raw_tot);
    }

    m_target->setProgressFormat(format);
    m_target->setProgress(raw_cur, raw_tot);

    const int64_t now = m_elapsed.elapsed();
    const int64_t delta_ms = now - m_last_speed_ms;
    if (delta_ms >= k_transfer_speed_interval_ms)
    {
        const int64_t delta_bytes = done_bytes - m_last_speed_bytes;
        const int64_t instant =
            delta_bytes > 0 ? (delta_bytes * 1000) / delta_ms : 0;
        if (m_smoothed_speed <= 0)
        {
            m_smoothed_speed = instant;
        }
        else
        {
            m_smoothed_speed = (instant * 35 + m_smoothed_speed * 65) / 100;
        }
        m_last_speed_ms = now;
        m_last_speed_bytes = done_bytes;
    }
    else if (m_smoothed_speed <= 0 && now >= 100 && done_bytes > 0)
    {
        m_smoothed_speed = (done_bytes * 1000) / now;
    }

    const int64_t details_done =
        (bar_tot > 0 && !bar_bytes) ? bar_cur : done_items;
    const int64_t details_total =
        (bar_tot > 0 && !bar_bytes) ? bar_tot : total_items;
    const int64_t details_capacity =
        (bar_shows_bytes && total_bytes > 0) ? total_bytes : 0;
    const QString text =
        Strings::formatTransferDetails(details_done, details_total, done_bytes,
                                       details_capacity, m_smoothed_speed);
    Q_EMIT m_target->details(text);
}

#include "moc_TransferProgress.cpp"
