// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QElapsedTimer>
#include <QMutex>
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
    std::atomic<int64_t> last_label_ms{-1000};

    QElapsedTimer timer;
    QMutex label_mutex;
    QString current_label;

    TransferProgress()
    {
        timer.start();
    }

    void addProgress(int64_t items, int64_t bytes)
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

    void maybeSetLabel(const QString& label)
    {
        if (label.isEmpty())
        {
            return;
        }
        const int64_t now = timer.elapsed();
        const int64_t prev = last_label_ms.load(std::memory_order_relaxed);
        if (now - prev < 40)
        {
            return;
        }
        if (label_mutex.tryLock())
        {
            last_label_ms.store(now, std::memory_order_relaxed);
            current_label = label;
            label_mutex.unlock();
        }
    }

    QString readLabel()
    {
        QString out;
        if (label_mutex.tryLock())
        {
            out = current_label;
            label_mutex.unlock();
        }
        return out;
    }
};

class TransferProgressReporter : public QObject
{
    Q_OBJECT

public:
    explicit TransferProgressReporter(Task* target, QObject* parent = nullptr);

    void start(std::shared_ptr<TransferProgress> state, int64_t start = 0,
               int64_t end = 0, int64_t scale = 0);
    void stop();

private slots:
    void onTick();

private:
    Task* m_target = nullptr;
    std::shared_ptr<TransferProgress> m_state;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    int64_t m_range_start = 0;
    int64_t m_range_end = 0;
    int64_t m_range_scale = 0;
    int64_t m_last_speed_ms = 0;
    int64_t m_last_speed_bytes = 0;
    int64_t m_smoothed_speed = 0;
    QString m_last_label;
};
