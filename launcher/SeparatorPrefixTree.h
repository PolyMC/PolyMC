#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <map>

template <char Tseparator>
class SeparatorPrefixTree
{
public:
    SeparatorPrefixTree(const QStringList& paths)
    {
        insert(paths);
    }

    SeparatorPrefixTree(bool contained = false) : m_contained(contained)
    {
    }

    void insert(const QStringList& paths)
    {
        for (const QString& path : paths)
        {
            insert(path);
        }
    }

    /// insert an exact path into the tree
    SeparatorPrefixTree& insert(QStringView path)
    {
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            auto& node = findOrInsertChild(path);
            node.m_contained = true;
            return node;
        }

        const QStringView prefix = path.first(separator_index);
        return findOrInsertChild(prefix).insert(
            path.sliced(separator_index + 1));
    }

    /// is the path fully contained in the tree?
    bool contains(QStringView path) const
    {
        const auto* node = find(path);
        return node != nullptr && node->contained();
    }

    /// does the tree cover a path? That means the prefix of the path is
    /// contained in the tree
    bool covers(QStringView path) const
    {
        // if we found some valid node, it's good enough. the tree covers the
        // path
        if (m_contained)
        {
            return true;
        }
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = m_children.find(path);
            if (found == m_children.end())
            {
                return false;
            }
            return found->second.covers(QStringView());
        }

        const QStringView prefix = path.first(separator_index);
        const auto found = m_children.find(prefix);
        if (found == m_children.end())
        {
            return false;
        }
        return found->second.covers(path.sliced(separator_index + 1));
    }

    /// return the contained path that covers the path specified
    QString cover(QStringView path) const
    {
        const qsizetype len = coverLength(path);
        if (len < 0)
        {
            return QString();
        }
        if (len == 0)
        {
            return QStringLiteral("");
        }
        return path.first(len).toString();
    }

    /// Does the path-specified node exist in the tree? It does not have to be
    /// contained.
    bool exists(QStringView path) const
    {
        return find(path) != nullptr;
    }

    /// find a node in the tree by name
    const SeparatorPrefixTree* find(QStringView path) const
    {
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = m_children.find(path);
            if (found == m_children.end())
            {
                return nullptr;
            }
            return &found->second;
        }

        const QStringView prefix = path.first(separator_index);
        const auto found = m_children.find(prefix);
        if (found == m_children.end())
        {
            return nullptr;
        }
        return found->second.find(path.sliced(separator_index + 1));
    }

    /// is this a leaf node?
    bool leaf() const
    {
        return m_children.empty();
    }

    /// is this node actually contained in the tree, or is it purely structural?
    bool contained() const
    {
        return m_contained;
    }

    /// Remove a path from the tree
    bool remove(QStringView path)
    {
        return removeInternal(path) != Failed;
    }

    /// Clear all children of this node tree node
    void clear()
    {
        m_children.clear();
    }

    QStringList toStringList() const
    {
        QStringList collected;
        for (const auto& [key, child] : m_children)
        {
            QStringList list = child.toStringList();
            for (qsizetype i = 0; i < list.size(); i++)
            {
                list[i] = key + QChar::fromLatin1(Tseparator) + list[i];
            }
            collected.append(list);
            if (child.m_contained)
            {
                collected.append(key);
            }
        }
        return collected;
    }

private:
    struct TransparentStringLess
    {
        using is_transparent = void;

        bool operator()(QStringView left, QStringView right) const noexcept
        {
            return left < right;
        }
    };

    SeparatorPrefixTree& findOrInsertChild(QStringView key)
    {
        auto it = m_children.find(key);
        if (it != m_children.end())
        {
            return it->second;
        }
        return m_children.emplace(key.toString(), SeparatorPrefixTree(false))
            .first->second;
    }

    qsizetype coverLength(QStringView path) const
    {
        if (m_contained)
        {
            return 0;
        }
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = m_children.find(path);
            if (found == m_children.end())
            {
                return -1;
            }
            const qsizetype nested = found->second.coverLength(QStringView());
            if (nested < 0)
            {
                return -1;
            }
            return nested == 0 ? path.size() : path.size() + 1 + nested;
        }

        const QStringView prefix = path.first(separator_index);
        const auto found = m_children.find(prefix);
        if (found == m_children.end())
        {
            return -1;
        }
        const qsizetype nested =
            found->second.coverLength(path.sliced(separator_index + 1));
        if (nested < 0)
        {
            return -1;
        }
        return nested == 0 ? prefix.size() : prefix.size() + 1 + nested;
    }

    enum Removal
    {
        Failed,
        Succeeded,
        HasChildren
    };

    Removal removeInternal(QStringView path = QStringView())
    {
        if (path.isEmpty())
        {
            if (!m_contained)
            {
                // remove all children - we are removing a prefix
                clear();
                return Succeeded;
            }
            m_contained = false;
            if (!m_children.empty())
            {
                return HasChildren;
            }
            return Succeeded;
        }

        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        const QStringView child_key =
            separator_index == -1 ? path : path.first(separator_index);
        const auto found = m_children.find(child_key);
        if (found == m_children.end())
        {
            return Failed;
        }

        const Removal removal_status =
            separator_index == -1
                ? found->second.removeInternal()
                : found->second.removeInternal(path.sliced(separator_index + 1));

        switch (removal_status)
        {
            case Failed:
            case HasChildren:
                return removal_status;
            case Succeeded:
                m_children.erase(found);
                if (m_contained || !m_children.empty())
                {
                    return HasChildren;
                }
                return Succeeded;
        }
        return Failed;
    }

    std::map<QString, SeparatorPrefixTree<Tseparator>, TransparentStringLess>
        m_children;
    bool m_contained = false;
};
