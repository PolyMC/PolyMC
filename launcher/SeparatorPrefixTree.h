#pragma once
#include <QString>
#include <QMap>
#include <QStringList>

template <char Tseparator>
class SeparatorPrefixTree
{
public:
    SeparatorPrefixTree(const QStringList& paths)
    {
        insert(paths);
    }

    SeparatorPrefixTree(bool contained = false)
    {
        m_contained = contained;
    }

    void insert(const QStringList& paths)
    {
        for (const QString& path : paths)
        {
            insert(path);
        }
    }

    /// insert an exact path into the tree
    SeparatorPrefixTree& insert(const QString& path)
    {
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            auto& node = children[path];
            node.m_contained = true;
            return node;
        }
        else
        {
            const QString prefix = path.left(separator_index);
            if (!children.contains(prefix))
            {
                children[prefix] = SeparatorPrefixTree(false);
            }
            return children[prefix].insert(path.mid(separator_index + 1));
        }
    }

    /// is the path fully contained in the tree?
    bool contains(const QString& path) const
    {
        const auto* node = find(path);
        return node != nullptr && node->contained();
    }

    /// does the tree cover a path? That means the prefix of the path is
    /// contained in the tree
    bool covers(const QString& path) const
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
            const auto found = children.find(path);
            if (found == children.end())
            {
                return false;
            }
            return found->covers(QString());
        }
        else
        {
            const QString prefix = path.left(separator_index);
            const auto found = children.find(prefix);
            if (found == children.end())
            {
                return false;
            }
            return found->covers(path.mid(separator_index + 1));
        }
    }

    /// return the contained path that covers the path specified
    QString cover(const QString& path) const
    {
        // if we found some valid node, it's good enough. the tree covers the
        // path
        if (m_contained)
        {
            return QStringLiteral("");
        }
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = children.find(path);
            if (found == children.end())
            {
                return QString();
            }
            const QString nested = found->cover(QString());
            if (nested.isNull())
            {
                return nested;
            }
            if (nested.isEmpty())
            {
                return path;
            }
            return path + QChar::fromLatin1(Tseparator) + nested;
        }
        else
        {
            const QString prefix = path.left(separator_index);
            const auto found = children.find(prefix);
            if (found == children.end())
            {
                return QString();
            }
            const QString nested = found->cover(path.mid(separator_index + 1));
            if (nested.isNull())
            {
                return nested;
            }
            if (nested.isEmpty())
            {
                return prefix;
            }
            return prefix + QChar::fromLatin1(Tseparator) + nested;
        }
    }

    /// Does the path-specified node exist in the tree? It does not have to be
    /// contained.
    bool exists(const QString& path) const
    {
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = children.find(path);
            return found != children.end();
        }
        else
        {
            const QString prefix = path.left(separator_index);
            const auto found = children.find(prefix);
            if (found == children.end())
            {
                return false;
            }
            return found->exists(path.mid(separator_index + 1));
        }
    }

    /// find a node in the tree by name
    const SeparatorPrefixTree* find(const QString& path) const
    {
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            const auto found = children.find(path);
            if (found == children.end())
            {
                return nullptr;
            }
            return &(*found);
        }
        else
        {
            const QString prefix = path.left(separator_index);
            const auto found = children.find(prefix);
            if (found == children.end())
            {
                return nullptr;
            }
            return found->find(path.mid(separator_index + 1));
        }
    }

    /// is this a leaf node?
    bool leaf() const
    {
        return children.isEmpty();
    }

    /// is this node actually contained in the tree, or is it purely structural?
    bool contained() const
    {
        return m_contained;
    }

    /// Remove a path from the tree
    bool remove(const QString& path)
    {
        return removeInternal(path) != Failed;
    }

    /// Clear all children of this node tree node
    void clear()
    {
        children.clear();
    }

    QStringList toStringList() const
    {
        QStringList collected;
        // collecting these is more expensive.
        auto iter = children.begin();
        while (iter != children.end())
        {
            QStringList list = iter.value().toStringList();
            for (int i = 0; i < list.size(); i++)
            {
                list[i] = iter.key() + QChar::fromLatin1(Tseparator) + list[i];
            }
            collected.append(list);
            if (iter->m_contained)
            {
                collected.append(iter.key());
            }
            iter++;
        }
        return collected;
    }

private:
    enum Removal
    {
        Failed,
        Succeeded,
        HasChildren
    };
    Removal removeInternal(const QString& path = QString())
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
            if (children.size())
            {
                return HasChildren;
            }
            return Succeeded;
        }
        Removal removal_status = Failed;
        QString child_to_remove;
        const auto separator_index = path.indexOf(QChar::fromLatin1(Tseparator));
        if (separator_index == -1)
        {
            child_to_remove = path;
            const auto found = children.find(child_to_remove);
            if (found == children.end())
            {
                return Failed;
            }
            removal_status = found->removeInternal();
        }
        else
        {
            child_to_remove = path.left(separator_index);
            const auto found = children.find(child_to_remove);
            if (found == children.end())
            {
                return Failed;
            }
            removal_status = found->removeInternal(path.mid(separator_index + 1));
        }
        switch (removal_status)
        {
            case Failed:
            case HasChildren:
            {
                return removal_status;
            }
            case Succeeded:
            {
                children.remove(child_to_remove);
                if (m_contained)
                {
                    return HasChildren;
                }
                if (children.size())
                {
                    return HasChildren;
                }
                return Succeeded;
            }
        }
        return Failed;
    }

private:
    QMap<QString, SeparatorPrefixTree<Tseparator>> children;
    bool m_contained = false;
};
