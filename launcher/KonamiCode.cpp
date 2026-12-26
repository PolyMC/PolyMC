#include "KonamiCode.h"

#include <array>
#include <QKeyEvent>

namespace
{
const std::array<Qt::Key, 10> g_konami_code = {
    {Qt::Key_Up, Qt::Key_Up, Qt::Key_Down, Qt::Key_Down, Qt::Key_Left,
     Qt::Key_Right, Qt::Key_Left, Qt::Key_Right, Qt::Key_B, Qt::Key_A}};
}

KonamiCode::KonamiCode(QObject* parent) : QObject(parent)
{
}

void KonamiCode::input(QEvent* event)
{
    if (event->type() == QEvent::KeyPress)
    {
        const auto* key_event = static_cast<const QKeyEvent*>(event);
        const auto key = Qt::Key(key_event->key());
        if (key == g_konami_code[m_progress])
        {
            m_progress++;
        }
        else
        {
            if (key == g_konami_code[0])
            {
                m_progress = (m_progress == 2) ? 2 : 1;
            }
            else
            {
                m_progress = 0;
            }
        }
        if (m_progress == static_cast<int>(g_konami_code.size()))
        {
            m_progress = 0;
            Q_EMIT triggered();
        }
    }
}

#include "moc_KonamiCode.cpp"
