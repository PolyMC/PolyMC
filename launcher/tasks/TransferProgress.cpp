// SPDX-License-Identifier: GPL-3.0-only

#include "TransferProgress.h"

#include "MMCStrings.h"
#include "tasks/Task.h"

#include <algorithm>
#include <utility>

namespace
{
constexpr int k_poll_interval_ms = 50;
constexpr int64_t k_speed_interval_ms = 250;
}  // namespace

TransferProgressReporter::TransferProgressReporter(Task* target,
                                                   QObject* parent)
    : QObject(parent), m_target(target)
{
    m_timer.setInterval(k_poll_interval_ms);
    connect(&m_timer, &QTimer::timeout, this,
            &TransferProgressReporter::onTick);
}

void TransferProgressReporter::start(std::shared_ptr<TransferProgress> state,
                                     int64_t start, int64_t end, int64_t scale)
{
    m_state = std::move(state);
    m_range_start = start;
    m_range_end = end;
    m_range_scale = scale;
    m_last_speed_ms = 0;
    m_last_speed_bytes = 0;
    m_smoothed_speed = 0;
    m_last_label.clear();
    m_elapsed.start();
    if (m_state)
    {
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

    int64_t raw_cur = 0;
    int64_t raw_tot = 0;
    if (bar_tot > 0)
    {
        raw_cur = bar_cur;
        raw_tot = bar_tot;
    }
    else if (total_bytes > 0)
    {
        raw_cur = done_bytes;
        raw_tot = total_bytes;
    }
    else if (total_items > 0)
    {
        raw_cur = done_items;
        raw_tot = total_items;
    }

    if (m_range_scale > 0)
    {
        if (raw_tot > 0)
        {
            const int64_t clamped = std::clamp<int64_t>(raw_cur, 0, raw_tot);
            const int64_t span = m_range_end - m_range_start;
            const int64_t mapped =
                m_range_start +
                static_cast<int64_t>((static_cast<double>(clamped) /
                                      static_cast<double>(raw_tot)) *
                                     static_cast<double>(span));
            m_target->setProgress(mapped, m_range_scale);
        }
        else
        {
            m_target->setProgress(m_range_start, m_range_scale);
        }
    }
    else
    {
        m_target->setProgress(raw_cur, raw_tot);
    }

    const int64_t now = m_elapsed.elapsed();
    const int64_t delta_ms = now - m_last_speed_ms;
    if (delta_ms >= k_speed_interval_ms)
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

    const QString label = m_state->readLabel();
    if (!label.isEmpty())
    {
        m_last_label = label;
    }

    const QString text = Strings::formatTransferDetails(
        done_items, total_items, done_bytes, total_bytes, m_smoothed_speed,
        m_last_label);
    if (!text.isEmpty())
    {
        emit m_target->details(text);
    }
}

#include "moc_TransferProgress.cpp"
