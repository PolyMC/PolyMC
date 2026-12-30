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

#pragma once

#ifdef QT_CORE_LIB
#include <QString>
#include <QtAssert>
#ifndef PMC_ASSERT
#define PMC_ASSERT(cond) Q_ASSERT(cond)
#endif
#else
#ifndef PMC_ASSERT
#include <cassert>
#define PMC_ASSERT(cond) assert(cond)
#endif
#endif

#include <concepts>
#include <initializer_list>
#include <memory>
#include <type_traits>
#include <utility>

// Strict C++20 across GCC 12.4+, Clang 17+, MSVC 19.29+ (VS2019).

struct UnexpectTag
{
    explicit UnexpectTag() = default;
};

inline constexpr UnexpectTag unexpect{};

template <typename T, typename E>
class [[nodiscard]] Expected;

template <typename E>
class [[nodiscard]] Unexpected;

namespace ResultDetail
{

template <typename T>
inline constexpr bool is_expected_v = false;
template <typename T, typename E>
inline constexpr bool is_expected_v<Expected<T, E>> = true;

template <typename T>
inline constexpr bool is_unexpected_v = false;
template <typename E>
inline constexpr bool is_unexpected_v<Unexpected<E>> = true;

template <typename E>
concept ValidUnexpected =
    std::is_object_v<E> && !std::is_array_v<E> && !is_unexpected_v<E> &&
    !std::is_const_v<E> && !std::is_volatile_v<E>;

template <typename T>
concept ValidExpectedValue =
    !std::is_reference_v<T> && !std::is_function_v<T> && !std::is_array_v<T> &&
    !std::is_same_v<std::remove_cv_t<T>, std::in_place_t> &&
    !std::is_same_v<std::remove_cv_t<T>, UnexpectTag> &&
    !is_unexpected_v<std::remove_cv_t<T>>;

template <typename T, typename U>
concept NotBoolFromExpected = !std::is_same_v<std::remove_cv_t<T>, bool> ||
                              !is_expected_v<std::remove_cvref_t<U>>;

template <typename T>
concept TriviallyCopyAssignable =
    std::is_trivially_copy_constructible_v<T> &&
    std::is_trivially_copy_assignable_v<T> &&
    std::is_trivially_destructible_v<T>;

template <typename T>
concept TriviallyMoveAssignable =
    std::is_trivially_move_constructible_v<T> &&
    std::is_trivially_move_assignable_v<T> &&
    std::is_trivially_destructible_v<T>;

template <typename T, typename E>
concept BinaryCopyAssignable =
    std::is_copy_assignable_v<T> && std::is_copy_constructible_v<T> &&
    std::is_copy_assignable_v<E> && std::is_copy_constructible_v<E> &&
    (std::is_nothrow_move_constructible_v<T> ||
     std::is_nothrow_move_constructible_v<E>);

template <typename T, typename E>
concept BinaryMoveAssignable =
    std::is_move_assignable_v<T> && std::is_move_constructible_v<T> &&
    std::is_move_assignable_v<E> && std::is_move_constructible_v<E> &&
    (std::is_nothrow_move_constructible_v<T> ||
     std::is_nothrow_move_constructible_v<E>);

template <typename T, typename U>
concept EqualityComparableWith = requires {
    {
        std::declval<const T&>() == std::declval<const U&>()
    } -> std::convertible_to<bool>;
};

template <typename T>
class ReinitGuard
{
    static_assert(std::is_nothrow_move_constructible_v<T>);

public:
    constexpr explicit ReinitGuard(T& value) noexcept
        : m_target(std::addressof(value)), m_temp(std::move(value))
    {
        std::destroy_at(m_target);
    }

    constexpr ~ReinitGuard()
    {
        if (m_target) [[unlikely]]
        {
            std::construct_at(m_target, std::move(m_temp));
        }
    }

    ReinitGuard(const ReinitGuard&) = delete;
    ReinitGuard& operator=(const ReinitGuard&) = delete;

    constexpr T&& release() noexcept
    {
        m_target = nullptr;
        return std::move(m_temp);
    }

private:
    T* m_target;
    T m_temp;
};

template <typename New, typename Old, typename Arg>
constexpr void reinitExpected(New* target, Old* old, Arg&& arg) noexcept(
    std::is_nothrow_constructible_v<New, Arg>)
{
    if constexpr (std::is_nothrow_constructible_v<New, Arg>)
    {
        std::destroy_at(old);
        std::construct_at(target, std::forward<Arg>(arg));
    }
    else if constexpr (std::is_nothrow_move_constructible_v<New>)
    {
        New temp(std::forward<Arg>(arg));
        std::destroy_at(old);
        std::construct_at(target, std::move(temp));
    }
    else
    {
        ReinitGuard<Old> guard(*old);
        std::construct_at(target, std::forward<Arg>(arg));
        (void)guard.release();
    }
}

template <typename T, typename E, typename U, typename G>
inline constexpr bool allow_unwrapping_v =
    (std::is_same_v<std::remove_cv_t<T>, bool> ||
     (!std::is_constructible_v<T, Expected<U, G>&> &&
      !std::is_constructible_v<T, Expected<U, G>> &&
      !std::is_constructible_v<T, const Expected<U, G>&> &&
      !std::is_constructible_v<T, const Expected<U, G>> &&
      !std::is_convertible_v<Expected<U, G>&, T> &&
      !std::is_convertible_v<Expected<U, G>&&, T> &&
      !std::is_convertible_v<const Expected<U, G>&, T> &&
      !std::is_convertible_v<const Expected<U, G>&&, T>)) &&
    !std::is_constructible_v<Unexpected<E>, Expected<U, G>&> &&
    !std::is_constructible_v<Unexpected<E>, Expected<U, G>> &&
    !std::is_constructible_v<Unexpected<E>, const Expected<U, G>&> &&
    !std::is_constructible_v<Unexpected<E>, const Expected<U, G>>;

template <typename E, typename U, typename G>
inline constexpr bool allow_void_unwrapping_v =
    !std::is_constructible_v<Unexpected<E>, Expected<U, G>&> &&
    !std::is_constructible_v<Unexpected<E>, Expected<U, G>> &&
    !std::is_constructible_v<Unexpected<E>, const Expected<U, G>&> &&
    !std::is_constructible_v<Unexpected<E>, const Expected<U, G>>;

}  // namespace ResultDetail

template <typename E>
class [[nodiscard]] Unexpected
{
    static_assert(ResultDetail::ValidUnexpected<E>);

public:
    constexpr Unexpected(const Unexpected&) = default;
    constexpr Unexpected(Unexpected&&) = default;

    template <typename U = E>
        requires(!std::is_same_v<std::remove_cvref_t<U>, Unexpected> &&
                 !std::is_same_v<std::remove_cvref_t<U>, std::in_place_t> &&
                 std::is_constructible_v<E, U>)
    constexpr explicit Unexpected(U&& error) noexcept(
        std::is_nothrow_constructible_v<E, U>)
        : m_error(std::forward<U>(error))
    {
    }

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Unexpected(std::in_place_t, Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, Args...>)
        : m_error(std::forward<Args>(args)...)
    {
    }

    template <typename U, typename... Args>
        requires std::is_constructible_v<E, std::initializer_list<U>&, Args...>
    constexpr explicit Unexpected(std::in_place_t, std::initializer_list<U> list,
                                  Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, std::initializer_list<U>&, Args...>)
        : m_error(list, std::forward<Args>(args)...)
    {
    }

    constexpr Unexpected& operator=(const Unexpected&) = default;
    constexpr Unexpected& operator=(Unexpected&&) = default;

    [[nodiscard]] constexpr const E& error() const& noexcept
    {
        return m_error;
    }
    [[nodiscard]] constexpr E& error() & noexcept
    {
        return m_error;
    }
    [[nodiscard]] constexpr const E&& error() const&& noexcept
    {
        return std::move(m_error);
    }
    [[nodiscard]] constexpr E&& error() && noexcept
    {
        return std::move(m_error);
    }

    constexpr void swap(Unexpected& other) noexcept(
        std::is_nothrow_swappable_v<E>)
        requires std::is_swappable_v<E>
    {
        using std::swap;
        swap(m_error, other.m_error);
    }

    friend constexpr void swap(Unexpected& lhs, Unexpected& rhs) noexcept(
        std::is_nothrow_swappable_v<E>)
        requires std::is_swappable_v<E>
    {
        lhs.swap(rhs);
    }

    template <typename U>
    [[nodiscard]] friend constexpr bool operator==(
        const Unexpected& lhs, const Unexpected<U>& rhs) noexcept(noexcept(bool(lhs.m_error == rhs.error())))
    {
        return lhs.m_error == rhs.error();
    }

private:
    E m_error;
};

template <typename E>
Unexpected(E) -> Unexpected<E>;

#if defined(QT_CORE_LIB) && defined(QT_USE_QSTRINGBUILDER)
template <typename A, typename B>
Unexpected(QStringBuilder<A, B>)
    -> Unexpected<typename QStringBuilder<A, B>::ConvertTo>;
#endif

template <typename T, typename E>
class [[nodiscard]] Expected
{
    static_assert(ResultDetail::ValidExpectedValue<T>);
    static_assert(ResultDetail::ValidUnexpected<E>);

    template <typename U, typename G>
    friend class Expected;

public:
    using value_type = T;
    using error_type = E;
    using unexpected_type = Unexpected<E>;

    template <typename U>
    using rebind = Expected<U, E>;

    constexpr Expected() noexcept(std::is_nothrow_default_constructible_v<T>)
        requires std::is_default_constructible_v<T>
        : m_value(), m_has_value(true)
    {
    }

    Expected(const Expected&) = delete;

    Expected(const Expected&)
        requires(std::is_trivially_copy_constructible_v<T> &&
                 std::is_trivially_copy_constructible_v<E>)
    = default;

    constexpr Expected(const Expected& other) noexcept(
        std::is_nothrow_copy_constructible_v<T> &&
        std::is_nothrow_copy_constructible_v<E>)
        requires(std::is_copy_constructible_v<T> &&
                 std::is_copy_constructible_v<E> &&
                 (!std::is_trivially_copy_constructible_v<T> ||
                  !std::is_trivially_copy_constructible_v<E>))
        : m_has_value(other.m_has_value)
    {
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_value), other.m_value);
        }
        else
        {
            std::construct_at(std::addressof(m_error), other.m_error);
        }
    }

    Expected(Expected&&) = delete;

    Expected(Expected&&)
        requires(std::is_trivially_move_constructible_v<T> &&
                 std::is_trivially_move_constructible_v<E>)
    = default;

    constexpr Expected(Expected&& other) noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        std::is_nothrow_move_constructible_v<E>)
        requires(std::is_move_constructible_v<T> &&
                 std::is_move_constructible_v<E> &&
                 (!std::is_trivially_move_constructible_v<T> ||
                  !std::is_trivially_move_constructible_v<E>))
        : m_has_value(other.m_has_value)
    {
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_value),
                              std::move(other.m_value));
        }
        else
        {
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
        }
    }

    template <typename U, typename G>
        requires(!std::is_same_v<Expected<U, G>, Expected> &&
                 std::is_constructible_v<T, const U&> &&
                 std::is_constructible_v<E, const G&> &&
                 ResultDetail::allow_unwrapping_v<T, E, U, G>)
    constexpr explicit(!std::is_convertible_v<const U&, T> ||
                       !std::is_convertible_v<const G&, E>)
        Expected(const Expected<U, G>& other) noexcept(
            std::is_nothrow_constructible_v<T, const U&> &&
            std::is_nothrow_constructible_v<E, const G&>)
        : m_has_value(other.m_has_value)
    {
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_value), other.m_value);
        }
        else
        {
            std::construct_at(std::addressof(m_error), other.m_error);
        }
    }

    template <typename U, typename G>
        requires(!std::is_same_v<Expected<U, G>, Expected> &&
                 std::is_constructible_v<T, U> &&
                 std::is_constructible_v<E, G> &&
                 ResultDetail::allow_unwrapping_v<T, E, U, G>)
    constexpr explicit(!std::is_convertible_v<U, T> ||
                       !std::is_convertible_v<G, E>)
        Expected(Expected<U, G>&& other) noexcept(
            std::is_nothrow_constructible_v<T, U> &&
            std::is_nothrow_constructible_v<E, G>)
        : m_has_value(other.m_has_value)
    {
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_value),
                              std::move(other.m_value));
        }
        else
        {
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
        }
    }

    template <typename U = std::remove_cv_t<T>>
        requires(!std::is_same_v<std::remove_cvref_t<U>, Expected> &&
                 !std::is_same_v<std::remove_cvref_t<U>, std::in_place_t> &&
                 !std::is_same_v<std::remove_cvref_t<U>, UnexpectTag> &&
                 !ResultDetail::is_unexpected_v<std::remove_cvref_t<U>> &&
                 ResultDetail::NotBoolFromExpected<T, U> &&
                 std::is_constructible_v<T, U>)
    constexpr explicit(!std::is_convertible_v<U, T>) Expected(U&& value) noexcept(
        std::is_nothrow_constructible_v<T, U>)
        : m_value(std::forward<U>(value)), m_has_value(true)
    {
    }

    template <typename G>
        requires std::is_constructible_v<E, const G&>
    constexpr explicit(!std::is_convertible_v<const G&, E>)
        Expected(const Unexpected<G>& other) noexcept(
            std::is_nothrow_constructible_v<E, const G&>)
        : m_error(other.error()), m_has_value(false)
    {
    }

    template <typename G>
        requires std::is_constructible_v<E, G>
    constexpr explicit(!std::is_convertible_v<G, E>)
        Expected(Unexpected<G>&& other) noexcept(
            std::is_nothrow_constructible_v<E, G>)
        : m_error(std::move(other).error()), m_has_value(false)
    {
    }

    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    constexpr explicit Expected(std::in_place_t, Args&&... args) noexcept(
        std::is_nothrow_constructible_v<T, Args...>)
        : m_value(std::forward<Args>(args)...), m_has_value(true)
    {
    }

    template <typename U, typename... Args>
        requires std::is_constructible_v<T, std::initializer_list<U>&, Args...>
    constexpr explicit Expected(std::in_place_t, std::initializer_list<U> list,
                                Args&&... args) noexcept(
        std::is_nothrow_constructible_v<T, std::initializer_list<U>&, Args...>)
        : m_value(list, std::forward<Args>(args)...), m_has_value(true)
    {
    }

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Expected(UnexpectTag, Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, Args...>)
        : m_error(std::forward<Args>(args)...), m_has_value(false)
    {
    }

    template <typename U, typename... Args>
        requires std::is_constructible_v<E, std::initializer_list<U>&, Args...>
    constexpr explicit Expected(UnexpectTag, std::initializer_list<U> list,
                                Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, std::initializer_list<U>&, Args...>)
        : m_error(list, std::forward<Args>(args)...), m_has_value(false)
    {
    }

    constexpr ~Expected()
        requires(std::is_trivially_destructible_v<T> &&
                 std::is_trivially_destructible_v<E>)
    = default;

    constexpr ~Expected()
        requires(!std::is_trivially_destructible_v<T> ||
                 !std::is_trivially_destructible_v<E>)
    {
        if (m_has_value)
        {
            if constexpr (!std::is_trivially_destructible_v<T>)
            {
                std::destroy_at(std::addressof(m_value));
            }
        }
        else
        {
            if constexpr (!std::is_trivially_destructible_v<E>)
            {
                std::destroy_at(std::addressof(m_error));
            }
        }
    }

    Expected& operator=(const Expected&) = delete;

    Expected& operator=(const Expected&)
        requires(ResultDetail::BinaryCopyAssignable<T, E> &&
                 ResultDetail::TriviallyCopyAssignable<T> &&
                 ResultDetail::TriviallyCopyAssignable<E>)
    = default;

    constexpr Expected& operator=(const Expected& other) noexcept(
        std::is_nothrow_copy_constructible_v<T> &&
        std::is_nothrow_copy_assignable_v<T> &&
        std::is_nothrow_copy_constructible_v<E> &&
        std::is_nothrow_copy_assignable_v<E>)
        requires(ResultDetail::BinaryCopyAssignable<T, E> &&
                 (!ResultDetail::TriviallyCopyAssignable<T> ||
                  !ResultDetail::TriviallyCopyAssignable<E>))
    {
        if (other.m_has_value)
        {
            assignValue(other.m_value);
        }
        else
        {
            assignError(other.m_error);
        }
        return *this;
    }

    Expected& operator=(Expected&&) = delete;

    Expected& operator=(Expected&&)
        requires(ResultDetail::BinaryMoveAssignable<T, E> &&
                 ResultDetail::TriviallyMoveAssignable<T> &&
                 ResultDetail::TriviallyMoveAssignable<E>)
    = default;

    constexpr Expected& operator=(Expected&& other) noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        std::is_nothrow_move_assignable_v<T> &&
        std::is_nothrow_move_constructible_v<E> &&
        std::is_nothrow_move_assignable_v<E>)
        requires(ResultDetail::BinaryMoveAssignable<T, E> &&
                 (!ResultDetail::TriviallyMoveAssignable<T> ||
                  !ResultDetail::TriviallyMoveAssignable<E>))
    {
        if (other.m_has_value)
        {
            assignValue(std::move(other.m_value));
        }
        else
        {
            assignError(std::move(other.m_error));
        }
        return *this;
    }

    template <typename U = std::remove_cv_t<T>>
        requires(!std::is_same_v<std::remove_cvref_t<U>, Expected> &&
                 !ResultDetail::is_unexpected_v<std::remove_cvref_t<U>> &&
                 std::is_constructible_v<T, U> &&
                 std::is_assignable_v<T&, U> &&
                 (std::is_nothrow_constructible_v<T, U> ||
                  std::is_nothrow_move_constructible_v<T> ||
                  std::is_nothrow_move_constructible_v<E>))
    constexpr Expected& operator=(U&& other) noexcept(
        std::is_nothrow_constructible_v<T, U> &&
        std::is_nothrow_assignable_v<T&, U>)
    {
        assignValue(std::forward<U>(other));
        return *this;
    }

    template <typename G>
        requires(std::is_constructible_v<E, const G&> &&
                 std::is_assignable_v<E&, const G&> &&
                 (std::is_nothrow_constructible_v<E, const G&> ||
                  std::is_nothrow_move_constructible_v<T> ||
                  std::is_nothrow_move_constructible_v<E>))
    constexpr Expected& operator=(const Unexpected<G>& other) noexcept(
        std::is_nothrow_constructible_v<E, const G&> &&
        std::is_nothrow_assignable_v<E&, const G&>)
    {
        assignError(other.error());
        return *this;
    }

    template <typename G>
        requires(std::is_constructible_v<E, G> &&
                 std::is_assignable_v<E&, G> &&
                 (std::is_nothrow_constructible_v<E, G> ||
                  std::is_nothrow_move_constructible_v<T> ||
                  std::is_nothrow_move_constructible_v<E>))
    constexpr Expected& operator=(Unexpected<G>&& other) noexcept(
        std::is_nothrow_constructible_v<E, G> &&
        std::is_nothrow_assignable_v<E&, G>)
    {
        assignError(std::move(other).error());
        return *this;
    }

    template <typename... Args>
        requires std::is_nothrow_constructible_v<T, Args...>
    constexpr T& emplace(Args&&... args) noexcept
    {
        if (m_has_value)
        {
            if constexpr (!std::is_trivially_destructible_v<T>)
            {
                std::destroy_at(std::addressof(m_value));
            }
        }
        else
        {
            if constexpr (!std::is_trivially_destructible_v<E>)
            {
                std::destroy_at(std::addressof(m_error));
            }
            m_has_value = true;
        }
        return *std::construct_at(std::addressof(m_value),
                                  std::forward<Args>(args)...);
    }

    constexpr void swap(Expected& other) noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        std::is_nothrow_swappable_v<T> &&
        std::is_nothrow_move_constructible_v<E> &&
        std::is_nothrow_swappable_v<E>)
        requires(std::is_swappable_v<T> && std::is_swappable_v<E> &&
                 std::is_move_constructible_v<T> &&
                 std::is_move_constructible_v<E> &&
                 (std::is_nothrow_move_constructible_v<T> ||
                  std::is_nothrow_move_constructible_v<E>))
    {
        using std::swap;
        if (m_has_value && other.m_has_value)
        {
            swap(m_value, other.m_value);
        }
        else if (m_has_value)
        {
            swapValueWithError(other);
        }
        else if (other.m_has_value)
        {
            other.swapValueWithError(*this);
        }
        else
        {
            swap(m_error, other.m_error);
        }
    }

    friend constexpr void swap(Expected& lhs, Expected& rhs) noexcept(
        noexcept(lhs.swap(rhs)))
        requires requires { lhs.swap(rhs); }
    {
        lhs.swap(rhs);
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return m_has_value;
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return m_has_value;
    }

    [[nodiscard]] constexpr T& value() & noexcept
    {
        PMC_ASSERT(m_has_value);
        return m_value;
    }
    [[nodiscard]] constexpr const T& value() const& noexcept
    {
        PMC_ASSERT(m_has_value);
        return m_value;
    }
    [[nodiscard]] constexpr T&& value() && noexcept
    {
        PMC_ASSERT(m_has_value);
        return std::move(m_value);
    }
    [[nodiscard]] constexpr const T&& value() const&& noexcept
    {
        PMC_ASSERT(m_has_value);
        return std::move(m_value);
    }

    [[nodiscard]] constexpr E& error() & noexcept
    {
        PMC_ASSERT(!m_has_value);
        return m_error;
    }
    [[nodiscard]] constexpr const E& error() const& noexcept
    {
        PMC_ASSERT(!m_has_value);
        return m_error;
    }
    [[nodiscard]] constexpr E&& error() && noexcept
    {
        PMC_ASSERT(!m_has_value);
        return std::move(m_error);
    }
    [[nodiscard]] constexpr const E&& error() const&& noexcept
    {
        PMC_ASSERT(!m_has_value);
        return std::move(m_error);
    }

    [[nodiscard]] constexpr Unexpected<E> takeError() & noexcept(
        std::is_nothrow_move_constructible_v<E>)
    {
        PMC_ASSERT(!m_has_value);
        return Unexpected<E>(std::move(m_error));
    }
    [[nodiscard]] constexpr Unexpected<E> takeError() && noexcept(
        std::is_nothrow_move_constructible_v<E>)
    {
        PMC_ASSERT(!m_has_value);
        return Unexpected<E>(std::move(m_error));
    }

    template <typename U = std::remove_cv_t<T>>
        requires(std::is_copy_constructible_v<T> && std::is_convertible_v<U, T>)
    [[nodiscard]] constexpr T valueOr(U&& fallback) const& noexcept(
        std::is_nothrow_copy_constructible_v<T> &&
        std::is_nothrow_convertible_v<U, T>)
    {
        if (m_has_value)
        {
            return m_value;
        }
        return static_cast<T>(std::forward<U>(fallback));
    }

    template <typename U = std::remove_cv_t<T>>
        requires(std::is_move_constructible_v<T> && std::is_convertible_v<U, T>)
    [[nodiscard]] constexpr T valueOr(U&& fallback) && noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        std::is_nothrow_convertible_v<U, T>)
    {
        if (m_has_value)
        {
            return std::move(m_value);
        }
        return static_cast<T>(std::forward<U>(fallback));
    }

    template <typename U, typename G>
        requires(!std::is_void_v<U> &&
                 ResultDetail::EqualityComparableWith<T, U> &&
                 ResultDetail::EqualityComparableWith<E, G>)
    [[nodiscard]] friend constexpr bool operator==(
        const Expected& lhs, const Expected<U, G>& rhs) noexcept(
        noexcept(bool(lhs.m_value == rhs.value())) &&
        noexcept(bool(lhs.m_error == rhs.error())))
    {
        if (lhs.m_has_value != rhs.hasValue())
        {
            return false;
        }
        if (lhs.m_has_value)
        {
            return lhs.m_value == rhs.value();
        }
        return lhs.m_error == rhs.error();
    }

    template <typename G>
        requires ResultDetail::EqualityComparableWith<E, G>
    [[nodiscard]] friend constexpr bool operator==(
        const Expected& lhs, const Unexpected<G>& rhs) noexcept(
        noexcept(bool(lhs.m_error == rhs.error())))
    {
        return !lhs.m_has_value && lhs.m_error == rhs.error();
    }

private:
    template <typename Arg>
    constexpr void assignValue(Arg&& arg) noexcept(
        std::is_nothrow_constructible_v<T, Arg> &&
        std::is_nothrow_assignable_v<T&, Arg>)
    {
        if (m_has_value)
        {
            m_value = std::forward<Arg>(arg);
        }
        else
        {
            ResultDetail::reinitExpected(std::addressof(m_value),
                                         std::addressof(m_error),
                                         std::forward<Arg>(arg));
            m_has_value = true;
        }
    }

    template <typename Arg>
    constexpr void assignError(Arg&& arg) noexcept(
        std::is_nothrow_constructible_v<E, Arg> &&
        std::is_nothrow_assignable_v<E&, Arg>)
    {
        if (m_has_value)
        {
            ResultDetail::reinitExpected(std::addressof(m_error),
                                         std::addressof(m_value),
                                         std::forward<Arg>(arg));
            m_has_value = false;
        }
        else
        {
            m_error = std::forward<Arg>(arg);
        }
    }

    constexpr void swapValueWithError(Expected& other) noexcept(
        std::is_nothrow_move_constructible_v<T> &&
        std::is_nothrow_move_constructible_v<E>)
    {
        if constexpr (std::is_nothrow_move_constructible_v<E>)
        {
            ResultDetail::ReinitGuard<E> guard(other.m_error);
            std::construct_at(std::addressof(other.m_value),
                              std::move(m_value));
            other.m_has_value = true;
            std::destroy_at(std::addressof(m_value));
            std::construct_at(std::addressof(m_error), guard.release());
            m_has_value = false;
        }
        else
        {
            ResultDetail::ReinitGuard<T> guard(m_value);
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
            m_has_value = false;
            std::destroy_at(std::addressof(other.m_error));
            std::construct_at(std::addressof(other.m_value), guard.release());
            other.m_has_value = true;
        }
    }

    union
    {
        std::remove_cv_t<T> m_value;
        E m_error;
    };
    bool m_has_value;
};

template <typename T, typename E>
    requires std::is_void_v<T>
class [[nodiscard]] Expected<T, E>
{
    static_assert(ResultDetail::ValidUnexpected<E>);

    template <typename U, typename G>
    friend class Expected;

    struct Empty
    {
    };

public:
    using value_type = T;
    using error_type = E;
    using unexpected_type = Unexpected<E>;

    template <typename U>
    using rebind = Expected<U, E>;

    constexpr Expected() noexcept : m_empty{}, m_has_value(true)
    {
    }

    Expected(const Expected&) = delete;

    Expected(const Expected&)
        requires std::is_trivially_copy_constructible_v<E>
    = default;

    constexpr Expected(const Expected& other) noexcept(
        std::is_nothrow_copy_constructible_v<E>)
        requires(std::is_copy_constructible_v<E> &&
                 !std::is_trivially_copy_constructible_v<E>)
        : m_empty{}, m_has_value(other.m_has_value)
    {
        if (!m_has_value)
        {
            std::construct_at(std::addressof(m_error), other.m_error);
        }
    }

    Expected(Expected&&) = delete;

    Expected(Expected&&)
        requires std::is_trivially_move_constructible_v<E>
    = default;

    constexpr Expected(Expected&& other) noexcept(
        std::is_nothrow_move_constructible_v<E>)
        requires(std::is_move_constructible_v<E> &&
                 !std::is_trivially_move_constructible_v<E>)
        : m_empty{}, m_has_value(other.m_has_value)
    {
        if (!m_has_value)
        {
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
        }
    }

    template <typename U, typename G>
        requires(!std::is_same_v<Expected<U, G>, Expected> &&
                 std::is_void_v<U> && std::is_constructible_v<E, const G&> &&
                 ResultDetail::allow_void_unwrapping_v<E, U, G>)
    constexpr explicit(!std::is_convertible_v<const G&, E>)
        Expected(const Expected<U, G>& other) noexcept(
            std::is_nothrow_constructible_v<E, const G&>)
        : m_empty{}, m_has_value(other.m_has_value)
    {
        if (!m_has_value)
        {
            std::construct_at(std::addressof(m_error), other.m_error);
        }
    }

    template <typename U, typename G>
        requires(!std::is_same_v<Expected<U, G>, Expected> &&
                 std::is_void_v<U> && std::is_constructible_v<E, G> &&
                 ResultDetail::allow_void_unwrapping_v<E, U, G>)
    constexpr explicit(!std::is_convertible_v<G, E>)
        Expected(Expected<U, G>&& other) noexcept(
            std::is_nothrow_constructible_v<E, G>)
        : m_empty{}, m_has_value(other.m_has_value)
    {
        if (!m_has_value)
        {
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
        }
    }

    template <typename G>
        requires std::is_constructible_v<E, const G&>
    constexpr explicit(!std::is_convertible_v<const G&, E>)
        Expected(const Unexpected<G>& other) noexcept(
            std::is_nothrow_constructible_v<E, const G&>)
        : m_error(other.error()), m_has_value(false)
    {
    }

    template <typename G>
        requires std::is_constructible_v<E, G>
    constexpr explicit(!std::is_convertible_v<G, E>)
        Expected(Unexpected<G>&& other) noexcept(
            std::is_nothrow_constructible_v<E, G>)
        : m_error(std::move(other).error()), m_has_value(false)
    {
    }

    constexpr explicit Expected(std::in_place_t) noexcept
        : m_empty{}, m_has_value(true)
    {
    }

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Expected(UnexpectTag, Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, Args...>)
        : m_error(std::forward<Args>(args)...), m_has_value(false)
    {
    }

    template <typename U, typename... Args>
        requires std::is_constructible_v<E, std::initializer_list<U>&, Args...>
    constexpr explicit Expected(UnexpectTag, std::initializer_list<U> list,
                                Args&&... args) noexcept(
        std::is_nothrow_constructible_v<E, std::initializer_list<U>&, Args...>)
        : m_error(list, std::forward<Args>(args)...), m_has_value(false)
    {
    }

    constexpr ~Expected()
        requires std::is_trivially_destructible_v<E>
    = default;

    constexpr ~Expected()
        requires(!std::is_trivially_destructible_v<E>)
    {
        if (!m_has_value)
        {
            std::destroy_at(std::addressof(m_error));
        }
    }

    Expected& operator=(const Expected&) = delete;

    Expected& operator=(const Expected&)
        requires(std::is_copy_assignable_v<E> &&
                 std::is_copy_constructible_v<E> &&
                 ResultDetail::TriviallyCopyAssignable<E>)
    = default;

    constexpr Expected& operator=(const Expected& other) noexcept(
        std::is_nothrow_copy_constructible_v<E> &&
        std::is_nothrow_copy_assignable_v<E>)
        requires(std::is_copy_assignable_v<E> &&
                 std::is_copy_constructible_v<E> &&
                 !ResultDetail::TriviallyCopyAssignable<E>)
    {
        if (other.m_has_value)
        {
            emplace();
        }
        else
        {
            assignError(other.m_error);
        }
        return *this;
    }

    Expected& operator=(Expected&&) = delete;

    Expected& operator=(Expected&&)
        requires(std::is_move_assignable_v<E> &&
                 std::is_move_constructible_v<E> &&
                 ResultDetail::TriviallyMoveAssignable<E>)
    = default;

    constexpr Expected& operator=(Expected&& other) noexcept(
        std::is_nothrow_move_constructible_v<E> &&
        std::is_nothrow_move_assignable_v<E>)
        requires(std::is_move_assignable_v<E> &&
                 std::is_move_constructible_v<E> &&
                 !ResultDetail::TriviallyMoveAssignable<E>)
    {
        if (other.m_has_value)
        {
            emplace();
        }
        else
        {
            assignError(std::move(other.m_error));
        }
        return *this;
    }

    template <typename G>
        requires(std::is_constructible_v<E, const G&> &&
                 std::is_assignable_v<E&, const G&>)
    constexpr Expected& operator=(const Unexpected<G>& other) noexcept(
        std::is_nothrow_constructible_v<E, const G&> &&
        std::is_nothrow_assignable_v<E&, const G&>)
    {
        assignError(other.error());
        return *this;
    }

    template <typename G>
        requires(std::is_constructible_v<E, G> && std::is_assignable_v<E&, G>)
    constexpr Expected& operator=(Unexpected<G>&& other) noexcept(
        std::is_nothrow_constructible_v<E, G> &&
        std::is_nothrow_assignable_v<E&, G>)
    {
        assignError(std::move(other).error());
        return *this;
    }

    constexpr void emplace() noexcept
    {
        if (!m_has_value)
        {
            if constexpr (!std::is_trivially_destructible_v<E>)
            {
                std::destroy_at(std::addressof(m_error));
            }
            std::construct_at(std::addressof(m_empty));
            m_has_value = true;
        }
    }

    constexpr void swap(Expected& other) noexcept(
        std::is_nothrow_move_constructible_v<E> &&
        std::is_nothrow_swappable_v<E>)
        requires(std::is_swappable_v<E> && std::is_move_constructible_v<E>)
    {
        using std::swap;
        if (m_has_value && other.m_has_value)
        {
            return;
        }
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_error),
                              std::move(other.m_error));
            m_has_value = false;
            std::destroy_at(std::addressof(other.m_error));
            std::construct_at(std::addressof(other.m_empty));
            other.m_has_value = true;
        }
        else if (other.m_has_value)
        {
            other.swap(*this);
        }
        else
        {
            swap(m_error, other.m_error);
        }
    }

    friend constexpr void swap(Expected& lhs, Expected& rhs) noexcept(
        noexcept(lhs.swap(rhs)))
        requires requires { lhs.swap(rhs); }
    {
        lhs.swap(rhs);
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return m_has_value;
    }

    [[nodiscard]] constexpr bool hasValue() const noexcept
    {
        return m_has_value;
    }

    constexpr void value() const noexcept
    {
        PMC_ASSERT(m_has_value);
    }

    [[nodiscard]] constexpr E& error() & noexcept
    {
        PMC_ASSERT(!m_has_value);
        return m_error;
    }
    [[nodiscard]] constexpr const E& error() const& noexcept
    {
        PMC_ASSERT(!m_has_value);
        return m_error;
    }
    [[nodiscard]] constexpr E&& error() && noexcept
    {
        PMC_ASSERT(!m_has_value);
        return std::move(m_error);
    }
    [[nodiscard]] constexpr const E&& error() const&& noexcept
    {
        PMC_ASSERT(!m_has_value);
        return std::move(m_error);
    }

    [[nodiscard]] constexpr Unexpected<E> takeError() & noexcept(
        std::is_nothrow_move_constructible_v<E>)
    {
        PMC_ASSERT(!m_has_value);
        return Unexpected<E>(std::move(m_error));
    }
    [[nodiscard]] constexpr Unexpected<E> takeError() && noexcept(
        std::is_nothrow_move_constructible_v<E>)
    {
        PMC_ASSERT(!m_has_value);
        return Unexpected<E>(std::move(m_error));
    }

    template <typename U, typename G>
        requires(std::is_void_v<U> &&
                 ResultDetail::EqualityComparableWith<E, G>)
    [[nodiscard]] friend constexpr bool operator==(
        const Expected& lhs, const Expected<U, G>& rhs) noexcept(
        noexcept(bool(lhs.m_error == rhs.error())))
    {
        if (lhs.m_has_value != rhs.hasValue())
        {
            return false;
        }
        if (lhs.m_has_value)
        {
            return true;
        }
        return lhs.m_error == rhs.error();
    }

    template <typename G>
        requires ResultDetail::EqualityComparableWith<E, G>
    [[nodiscard]] friend constexpr bool operator==(
        const Expected& lhs, const Unexpected<G>& rhs) noexcept(
        noexcept(bool(lhs.m_error == rhs.error())))
    {
        return !lhs.m_has_value && lhs.m_error == rhs.error();
    }

private:
    template <typename Arg>
    constexpr void assignError(Arg&& arg) noexcept(
        std::is_nothrow_constructible_v<E, Arg> &&
        std::is_nothrow_assignable_v<E&, Arg>)
    {
        if (m_has_value)
        {
            std::construct_at(std::addressof(m_error), std::forward<Arg>(arg));
            m_has_value = false;
        }
        else
        {
            m_error = std::forward<Arg>(arg);
        }
    }

    union
    {
        Empty m_empty;
        E m_error;
    };
    bool m_has_value;
};

#ifdef QT_CORE_LIB
template <typename T = void, typename E = QString>
using Result = Expected<T, E>;
#endif

#define PTRY_CONCAT_IMPL(a, b) a##b
#define PTRY_CONCAT(a, b) PTRY_CONCAT_IMPL(a, b)

#define PTRY_IMPL(res, ...)         \
    do                              \
    {                               \
        auto res = (__VA_ARGS__);   \
        if (!res)                   \
        {                           \
            return res.takeError(); \
        }                           \
    } while (false)

#define PTRY_ASSIGN_IMPL(res, target, ...) \
    do                                     \
    {                                      \
        auto res = (__VA_ARGS__);          \
        if (!res)                          \
        {                                  \
            return res.takeError();        \
        }                                  \
        (target) = std::move(res).value(); \
    } while (false)

// Expands to multiple statements in the enclosing scope; always use inside a
// braced block.
#define PTRY_VAR_IMPL(res, decl, ...) \
    auto res = (__VA_ARGS__);         \
    if (!res)                         \
    {                                 \
        return res.takeError();       \
    }                                 \
    decl = std::move(res).value()

#define PTRY(...) PTRY_IMPL(PTRY_CONCAT(ptry_res_, __LINE__), __VA_ARGS__)
#define PTRY_ASSIGN(target, ...) \
    PTRY_ASSIGN_IMPL(PTRY_CONCAT(ptry_res_, __LINE__), target, __VA_ARGS__)
#define PTRY_VAR(decl, ...) \
    PTRY_VAR_IMPL(PTRY_CONCAT(ptry_res_, __LINE__), decl, __VA_ARGS__)
