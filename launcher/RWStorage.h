#pragma once
#include <QWriteLocker>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QMap>
#include <QSet>

template <typename K, typename V>
class RWStorage
{
public:
    void add(const K& key, const V& value)
    {
        QWriteLocker l(&lock);
        cache[key] = value;
        stale_entries.remove(key);
    }
    V get(const K& key) const
    {
        QReadLocker l(&lock);
        auto it = cache.constFind(key);
        if (it != cache.constEnd())
        {
            return it.value();
        }
        return V();
    }
    bool get(const K& key, V& value) const
    {
        QReadLocker l(&lock);
        auto it = cache.constFind(key);
        if (it != cache.constEnd())
        {
            value = it.value();
            return true;
        }
        return false;
    }
    bool has(const K& key) const
    {
        QReadLocker l(&lock);
        return cache.contains(key);
    }
    bool stale(const K& key) const
    {
        QReadLocker l(&lock);
        if (!cache.contains(key))
        {
            return true;
        }
        return stale_entries.contains(key);
    }
    void setStale(const K& key)
    {
        QWriteLocker l(&lock);
        if (cache.contains(key))
        {
            stale_entries.insert(key);
        }
    }
    void clear()
    {
        QWriteLocker l(&lock);
        cache.clear();
        stale_entries.clear();
    }

private:
    mutable QReadWriteLock lock;
    QMap<K, V> cache;
    QSet<K> stale_entries;
};
