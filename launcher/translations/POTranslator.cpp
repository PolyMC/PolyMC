#include "POTranslator.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QFile>
#include <QHash>
#include <cctype>
#include <utility>

struct POEntry
{
    QString text;
    bool fuzzy;
};

struct POTranslatorPrivate
{
    QString filename;
    QHash<QByteArray, POEntry> mapping;
    QHash<QByteArray, POEntry> mapping_disambiguatrion;
    bool loaded = false;

    void reload();
};

class ParserArray : public QByteArray
{
public:
    ParserArray(const QByteArray& in) : QByteArray(in)
    {
    }
    bool chomp(const char* data, int length)
    {
        if (startsWith(data))
        {
            remove(0, length);
            return true;
        }
        return false;
    }
    bool chompString(QByteArray& appendHere)
    {
        QByteArray msg;
        bool escape = false;
        if (size() < 2)
        {
            qCDebug(lcLauncher) << "String fragment is too short";
            return false;
        }
        if (!startsWith('"'))
        {
            qCDebug(lcLauncher) << "String fragment does not start with \"";
            return false;
        }
        if (!endsWith('"'))
        {
            qCDebug(lcLauncher)
                << "String fragment does not end with \", instead, there is"
                << at(size() - 1);
            return false;
        }
        for (int i = 1; i < size() - 1; i++)
        {
            char c = operator[](i);
            if (escape)
            {
                switch (c)
                {
                    case 'r':
                        msg += '\r';
                        break;
                    case 'n':
                        msg += '\n';
                        break;
                    case 't':
                        msg += '\t';
                        break;
                    case 'v':
                        msg += '\v';
                        break;
                    case 'a':
                        msg += '\a';
                        break;
                    case 'b':
                        msg += '\b';
                        break;
                    case 'f':
                        msg += '\f';
                        break;
                    case '"':
                        msg += '"';
                        break;
                    case '\\':
                        msg.append('\\');
                        break;
                    case '0':
                    case '1':
                    case '2':
                    case '3':
                    case '4':
                    case '5':
                    case '6':
                    case '7':
                    {
                        int octal_start = i;
                        while (i < size() - 1 && i - octal_start < 3 &&
                               (c = operator[](i)) >= '0' && c <= '7')
                        {
                            i++;
                        }
                        msg += static_cast<char>(
                            mid(octal_start, i - octal_start)
                                .toUInt(nullptr, 8));
                        // i is on the first character after the escape now,
                        // step back so the loop doesn't skip it
                        i--;
                        break;
                    }
                    case 'x':
                    {
                        // chomp the 'x'
                        i++;
                        int hex_start = i;
                        while (i < size() - 1 &&
                               std::isxdigit(
                                   static_cast<unsigned char>(operator[](i))))
                        {
                            i++;
                        }
                        if (i == hex_start)
                        {
                            qCDebug(lcLauncher) << "Invalid empty hex escape sequence";
                            return false;
                        }
                        msg += static_cast<char>(
                            mid(hex_start, i - hex_start).toUInt(nullptr, 16));
                        // i is on the first character after the escape now,
                        // step back so the loop doesn't skip it
                        i--;
                        break;
                    }
                    default:
                    {
                        qCDebug(lcLauncher) << "Invalid escape sequence character:" << c;
                        return false;
                    }
                }
                escape = false;
            }
            else if (c == '\\')
            {
                escape = true;
            }
            else
            {
                msg += c;
            }
        }
        if (escape)
        {
            qCDebug(lcLauncher) << "Unterminated escape sequence...";
            return false;
        }
        appendHere += msg;
        return true;
    }
};

namespace
{
void endEntry(QByteArray& context, QByteArray& id, QByteArray& str,
              bool& fuzzy, bool& next, QHash<QByteArray, POEntry>& mapping,
              QHash<QByteArray, POEntry>& disambiguated)
{
    auto strStr = QString::fromUtf8(str);
    // NOTE: PO header has empty id. We skip it.
    if (!id.isEmpty())
    {
        QByteArray disambiguation;
        const int sep = context.indexOf('|');
        if (sep != -1)
        {
            disambiguation = context.mid(sep + 1);
            context.truncate(sep);
        }
        auto normalKey = context + "|" + id;
        mapping.insert(normalKey, {strStr, fuzzy});
        if (!disambiguation.isEmpty())
        {
            auto disambiguationKey = context + "|" + id + "@" + disambiguation;
            disambiguated.insert(disambiguationKey, {strStr, fuzzy});
        }
    }
    context.clear();
    id.clear();
    str.clear();
    fuzzy = next;
    next = false;
}
}  // namespace

void POTranslatorPrivate::reload()
{
    QFile file(filename);
    if (!file.open(QFile::OpenMode::enum_type::ReadOnly |
                   QFile::OpenMode::enum_type::Text))
    {
        qCDebug(lcLauncher) << "Failed to open PO file:" << filename;
        return;
    }

    QByteArray context;
    QByteArray id;
    QByteArray str;
    bool fuzzy = false;
    bool nextFuzzy = false;

    enum class Mode
    {
        First,
        MessageContext,
        MessageId,
        MessageString
    } mode = Mode::First;

    int lineNumber = 0;
    QHash<QByteArray, POEntry> newMapping;
    QHash<QByteArray, POEntry> newMapping_disambiguation;
    while (!file.atEnd())
    {
        ParserArray line = file.readLine();
        if (line.endsWith('\n'))
        {
            line.resize(line.size() - 1);
        }
        if (line.endsWith('\r'))
        {
            line.resize(line.size() - 1);
        }

        if (!line.size())
        {
            // NIL
        }
        else if (line[0] == '#')
        {
            if (line.contains(", fuzzy"))
            {
                nextFuzzy = true;
            }
        }
        else if (line.startsWith('"'))
        {
            QByteArray temp;
            QByteArray* out = &temp;

            switch (mode)
            {
                case Mode::First:
                    qCDebug(lcLauncher) << "Unexpected escaped string during initial "
                                "state... line:"
                             << lineNumber;
                    return;
                case Mode::MessageString:
                    out = &str;
                    break;
                case Mode::MessageContext:
                    out = &context;
                    break;
                case Mode::MessageId:
                    out = &id;
                    break;
            }
            if (!line.chompString(*out))
            {
                qCDebug(lcLauncher) << "Badly formatted string on line:" << lineNumber;
                return;
            }
        }
        else if (line.chomp("msgctxt ", 8))
        {
            switch (mode)
            {
                case Mode::First:
                    break;
                case Mode::MessageString:
                    endEntry(context, id, str, fuzzy, nextFuzzy, newMapping,
                             newMapping_disambiguation);
                    break;
                case Mode::MessageContext:
                case Mode::MessageId:
                    qCDebug(lcLauncher) << "Unexpected msgctxt line:" << lineNumber;
                    return;
            }
            if (line.chompString(context))
            {
                mode = Mode::MessageContext;
            }
        }
        else if (line.chomp("msgid ", 6))
        {
            switch (mode)
            {
                case Mode::MessageContext:
                case Mode::First:
                    break;
                case Mode::MessageString:
                    endEntry(context, id, str, fuzzy, nextFuzzy, newMapping,
                             newMapping_disambiguation);
                    break;
                case Mode::MessageId:
                    qCDebug(lcLauncher) << "Unexpected msgid line:" << lineNumber;
                    return;
            }
            if (line.chompString(id))
            {
                mode = Mode::MessageId;
            }
        }
        else if (line.chomp("msgstr ", 7))
        {
            switch (mode)
            {
                case Mode::First:
                case Mode::MessageString:
                case Mode::MessageContext:
                    qCDebug(lcLauncher) << "Unexpected msgstr line:" << lineNumber;
                    return;
                case Mode::MessageId:
                    break;
            }
            if (line.chompString(str))
            {
                mode = Mode::MessageString;
            }
        }
        else
        {
            qCDebug(lcLauncher) << "I did not understand line: " << lineNumber << ":"
                     << QString::fromUtf8(line);
        }
        lineNumber++;
    }
    endEntry(context, id, str, fuzzy, nextFuzzy, newMapping,
             newMapping_disambiguation);
    mapping = std::move(newMapping);
    mapping_disambiguatrion = std::move(newMapping_disambiguation);
    loaded = true;
}

POTranslator::POTranslator(const QString& filename, QObject* parent)
    : QTranslator(parent), d(std::make_unique<POTranslatorPrivate>())
{
    d->filename = filename;
    d->reload();
}

POTranslator::~POTranslator() = default;

QString POTranslator::translate(const char* context, const char* sourceText,
                                const char* disambiguation, int /*n*/) const
{
    if (disambiguation)
    {
        auto disambiguationKey = QByteArray(context) + "|" +
                                 QByteArray(sourceText) + "@" +
                                 QByteArray(disambiguation);
        auto iter = d->mapping_disambiguatrion.find(disambiguationKey);
        if (iter != d->mapping_disambiguatrion.end())
        {
            auto& entry = *iter;
            if (entry.text.isEmpty())
            {
                qCDebug(lcLauncher) << "Translation entry has no content:"
                         << disambiguationKey;
            }
            if (entry.fuzzy)
            {
                qCDebug(lcLauncher) << "Translation entry is fuzzy:" << disambiguationKey
                         << "->" << entry.text;
            }
            return entry.text;
        }
    }
    auto key = QByteArray(context) + "|" + QByteArray(sourceText);
    auto iter = d->mapping.find(key);
    if (iter != d->mapping.end())
    {
        auto& entry = *iter;
        if (entry.text.isEmpty())
        {
            qCDebug(lcLauncher) << "Translation entry has no content:" << key;
        }
        if (entry.fuzzy)
        {
            qCDebug(lcLauncher) << "Translation entry is fuzzy:" << key << "->"
                     << entry.text;
        }
        return entry.text;
    }
    return QString();
}

bool POTranslator::isEmpty() const
{
    return !d->loaded;
}

#include "moc_POTranslator.cpp"
