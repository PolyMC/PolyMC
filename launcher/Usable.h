#pragma once

#include <cstddef>
#include <memory>
#include <utility>

class Usable;

/**
 * Base class for things that can be used by multiple other things and we want
 * to track the use count.
 *
 * @see UseLock
 */
class Usable
{
    friend class UseLock;

public:
    virtual ~Usable() = default;

    size_t useCount() const noexcept
    {
        return m_useCount;
    }
    bool isInUse() const noexcept
    {
        return m_useCount > 0;
    }

protected:
    virtual void decrementUses()
    {
        m_useCount--;
    }
    virtual void incrementUses()
    {
        m_useCount++;
    }

private:
    size_t m_useCount = 0;
};

/**
 * Lock class to use for keeping track of uses of other things derived from
 * Usable
 *
 * @see Usable
 */
class UseLock
{
public:
    explicit UseLock(std::shared_ptr<Usable> usable)
        : m_usable(std::move(usable))
    {
        // this doesn't use shared pointer use count, because that wouldn't be
        // correct. this count is separate.
        if (m_usable)
        {
            m_usable->incrementUses();
        }
    }
    ~UseLock()
    {
        if (m_usable)
        {
            m_usable->decrementUses();
        }
    }

    UseLock(const UseLock&) = delete;
    UseLock& operator=(const UseLock&) = delete;
    UseLock(UseLock&&) = delete;
    UseLock& operator=(UseLock&&) = delete;

private:
    std::shared_ptr<Usable> m_usable;
};
