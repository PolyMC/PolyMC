#pragma once

#include <QObject>

#include <memory>
#include <utility>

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

/**
 * A unique pointer alias intended for derivatives of QObject. Calls
 * deleteLater() instead of destroying the contained object immediately.
 */
template <typename T>
using unique_qobject_ptr = std::unique_ptr<T, QObjectDeleteLater>;

template <typename T, typename... Args>
unique_qobject_ptr<T> makeUniqueQObjectPtr(Args&&... args)
{
    return unique_qobject_ptr<T>(new T(std::forward<Args>(args)...));
}

template <typename T, typename... Args>
std::shared_ptr<T> makeSharedQObject(Args&&... args)
{
    return std::shared_ptr<T>(new T(std::forward<Args>(args)...),
                              QObjectDeleteLater{});
}
