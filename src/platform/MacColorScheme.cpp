#include "ColorScheme.h"

#include <QGuiApplication>
#include <QStyleHints>

namespace omaweb {

// The Cocoa theme takes the request, so nothing stands in front of it.
void setColorScheme(Qt::ColorScheme scheme)
{
    QGuiApplication::styleHints()->setColorScheme(scheme);
}

} // namespace omaweb
