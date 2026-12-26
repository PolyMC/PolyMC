#pragma once

#include <QEvent>
#include <QObject>

class KonamiCode : public QObject
{
    Q_OBJECT
public:
    KonamiCode(QObject* parent = nullptr);
    void input(QEvent* event);

signals:
    void triggered();

private:
    int m_progress = 0;
};
