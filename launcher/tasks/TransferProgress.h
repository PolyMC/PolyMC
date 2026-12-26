// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>
#include <cstdint>
#include <memory>

class Task;

struct TransferProgress
{
    std::atomic<int64_t> done_items{0};
    std::atomic<int64_t> total_items{0};
    std::atomic<int64_t> done_bytes{0};
    std::atomic<int64_t> total_bytes{0};
    std::atomic<int64_t> bar_current{0};
    std::atomic<int64_t> bar_total{0};
    std::atomic<bool> bar_is_bytes{false};

    void addProgress(int64_t items, int64_t bytes) noexcept
    {
        if (items > 0)
        {
            done_items.fetch_add(items, std::memory_order_relaxed);
        }
        if (bytes > 0)
        {
            done_bytes.fetch_add(bytes, std::memory_order_relaxed);
        }
    }
};

class TransferProgressReporter : public QObject
{
    Q_OBJECT

public:
    explicit TransferProgressReporter(Task* target, QObject* parent = nullptr);

    void start(std::shared_ptr<TransferProgress> state,
               const QString& prefix = {});
    void stop();

private Q_SLOTS:
    void onTick();

private:
    Task* m_target = nullptr;
    std::shared_ptr<TransferProgress> m_state;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    QString m_status_prefix;
    int64_t m_last_speed_ms = 0;
    int64_t m_last_speed_bytes = 0;
    int64_t m_smoothed_speed = 0;
    int64_t m_last_status_items = -1;
    int64_t m_last_status_bytes = -1;
};
