#pragma once

#include <QObject>
#include <QSharedPointer>

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

/**
 * A unique pointer class with unique pointer semantics intended for derivates
 * of QObject. Calls deleteLater() instead of destroying the contained object
 * immediately.
 */
template <typename T>
class unique_qobject_ptr
{
public:
    using pointer = T*;
    using element_type = T;

    constexpr unique_qobject_ptr() noexcept = default;
    constexpr unique_qobject_ptr(std::nullptr_t) noexcept
    {
    }
    explicit unique_qobject_ptr(T* ptr) noexcept : m_ptr(ptr)
    {
    }

    unique_qobject_ptr(const unique_qobject_ptr&) = delete;
    unique_qobject_ptr& operator=(const unique_qobject_ptr&) = delete;

    unique_qobject_ptr(unique_qobject_ptr&& other) noexcept
        : m_ptr(std::exchange(other.m_ptr, nullptr))
    {
    }

    template <typename Derived,
              std::enable_if_t<std::is_convertible_v<Derived*, T*>, int> = 0>
    unique_qobject_ptr(unique_qobject_ptr<Derived>&& other) noexcept
        : m_ptr(other.release())
    {
    }

    ~unique_qobject_ptr()
    {
        reset();
    }

    unique_qobject_ptr& operator=(unique_qobject_ptr&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    template <typename Derived,
              std::enable_if_t<std::is_convertible_v<Derived*, T*>, int> = 0>
    unique_qobject_ptr& operator=(unique_qobject_ptr<Derived>&& other) noexcept
    {
        reset(other.release());
        return *this;
    }

    unique_qobject_ptr& operator=(std::nullptr_t) noexcept
    {
        reset();
        return *this;
    }

    T* release() noexcept
    {
        return std::exchange(m_ptr, nullptr);
    }

    void reset(T* ptr = nullptr) noexcept
    {
        T* old = std::exchange(m_ptr, ptr);
        if (old != nullptr)
        {
            static_cast<QObject*>(old)->deleteLater();
        }
    }

    void swap(unique_qobject_ptr& other) noexcept
    {
        std::swap(m_ptr, other.m_ptr);
    }

    T* get() const noexcept
    {
        return m_ptr;
    }

    explicit operator bool() const noexcept
    {
        return m_ptr != nullptr;
    }

    T& operator*() const noexcept
    {
        return *m_ptr;
    }

    T* operator->() const noexcept
    {
        return m_ptr;
    }

private:
    T* m_ptr = nullptr;
};

template <typename T>
void swap(unique_qobject_ptr<T>& lhs, unique_qobject_ptr<T>& rhs) noexcept
{
    lhs.swap(rhs);
}

template <typename T1, typename T2>
bool operator==(const unique_qobject_ptr<T1>& lhs,
                const unique_qobject_ptr<T2>& rhs) noexcept
{
    return lhs.get() == rhs.get();
}

template <typename T1, typename T2>
bool operator!=(const unique_qobject_ptr<T1>& lhs,
                const unique_qobject_ptr<T2>& rhs) noexcept
{
    return lhs.get() != rhs.get();
}

template <typename T>
bool operator==(const unique_qobject_ptr<T>& lhs, std::nullptr_t) noexcept
{
    return !lhs;
}

template <typename T>
bool operator==(std::nullptr_t, const unique_qobject_ptr<T>& rhs) noexcept
{
    return !rhs;
}

template <typename T>
bool operator!=(const unique_qobject_ptr<T>& lhs, std::nullptr_t) noexcept
{
    return static_cast<bool>(lhs);
}

template <typename T>
bool operator!=(std::nullptr_t, const unique_qobject_ptr<T>& rhs) noexcept
{
    return static_cast<bool>(rhs);
}

template <typename T, typename... Args>
unique_qobject_ptr<T> makeUniqueQObjectPtr(Args&&... args)
{
    return unique_qobject_ptr<T>(new T(std::forward<Args>(args)...));
}

struct QObjectDeleteLater
{
    void operator()(QObject* obj) const noexcept
    {
        if (obj != nullptr)
        {
            obj->deleteLater();
        }
    }
};

template <typename T, typename... Args>
std::shared_ptr<T> makeSharedQObject(Args&&... args)
{
    return std::shared_ptr<T>(new T(std::forward<Args>(args)...),
                              QObjectDeleteLater{});
}

/**
 * A shared pointer class with shared pointer semantics intended for derivates
 * of QObject Calls deleteLater() instead of destroying the contained object
 * immediately
 */
template <typename T>
class shared_qobject_ptr : public QSharedPointer<T>
{
public:
    constexpr shared_qobject_ptr() : QSharedPointer<T>()
    {
    }
    shared_qobject_ptr(T* ptr)
        : QSharedPointer<T>(ptr ? QSharedPointer<T>(ptr, &QObject::deleteLater)
                                : QSharedPointer<T>())
    {
    }
    constexpr shared_qobject_ptr(std::nullptr_t) noexcept
        : QSharedPointer<T>(nullptr)
    {
    }

    template <typename Derived>
    constexpr shared_qobject_ptr(const shared_qobject_ptr<Derived>& other)
        : QSharedPointer<T>(other)
    {
    }

    void reset()
    {
        QSharedPointer<T>::reset();
    }
    void reset(const shared_qobject_ptr<T>& other)
    {
        shared_qobject_ptr<T> t(other);
        this->swap(t);
    }
};
