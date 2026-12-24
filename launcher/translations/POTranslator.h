#pragma once

#include <QString>
#include <QTranslator>
#include <memory>

struct POTranslatorPrivate;

class POTranslator : public QTranslator
{
    Q_OBJECT
public:
    explicit POTranslator(const QString& filename, QObject* parent = nullptr);
    virtual ~POTranslator();
    QString translate(const char* context, const char* sourceText,
                      const char* disambiguation, int n) const override;
    bool isEmpty() const override;

private:
    std::unique_ptr<POTranslatorPrivate> d;
};
