#include "cvatnative/ui/Appearance.h"

#include "cvatnative/core/Settings.h"
#include "cvatnative/ui/Icons.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

#include <memory>

namespace cvat {

namespace {

struct SystemAppearance {
    QString style;
    QPalette palette;
    QFont font;
};

const SystemAppearance& systemAppearance()
{
    static const SystemAppearance saved{
        QApplication::style()->name(),
        QApplication::palette(),
        QApplication::font(),
    };
    return saved;
}

QPalette darkPalette()
{
    const QColor window(32, 38, 49);
    const QColor base(22, 27, 36);
    const QColor text(232, 237, 245);
    const QColor highlight(56, 91, 199);
    const QColor disabled(134, 146, 164);

    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, QColor(27, 33, 43));
    palette.setColor(QPalette::Mid, QColor(64, 75, 94));
    palette.setColor(QPalette::Midlight, QColor(48, 58, 74));
    palette.setColor(QPalette::ToolTipBase, window);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, QColor(39, 47, 60));
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Link, QColor(147, 178, 255));
    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::PlaceholderText, QColor(160, 160, 160));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::Highlight, window);
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, disabled);
    return palette;
}

QPalette lightPalette()
{
    const std::unique_ptr<QStyle> fusion(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette palette = fusion ? fusion->standardPalette() : QPalette();
    palette.setColor(QPalette::Window, QColor(245, 247, 251));
    palette.setColor(QPalette::AlternateBase, QColor(247, 249, 252));
    palette.setColor(QPalette::Button, QColor(250, 251, 253));
    palette.setColor(QPalette::Mid, QColor(198, 207, 221));
    palette.setColor(QPalette::Midlight, QColor(225, 231, 241));
    palette.setColor(QPalette::Link, QColor(43, 75, 174));
    palette.setColor(QPalette::Highlight, QColor(52, 84, 186));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    return palette;
}

} // namespace

void applyAppearance()
{
    const SystemAppearance& system = systemAppearance();
    const auto& settings = Settings::instance();
    const QString mode = settings.themeMode();

    // setStyle resets the palette, so the palette is set afterwards.
    if (mode == QLatin1String("light") || mode == QLatin1String("dark")) {
        QApplication::setStyle(QStringLiteral("Fusion"));
        QApplication::setPalette(mode == QLatin1String("dark") ? darkPalette() : lightPalette());
    } else {
        QApplication::setStyle(system.style);
        QApplication::setPalette(system.palette);
    }

    QFont font = system.font;
    if (!settings.fontFamily().isEmpty()) {
        font.setFamily(settings.fontFamily());
    }
    if (settings.fontPointSize() > 0) {
        font.setPointSize(settings.fontPointSize());
    }
    QApplication::setFont(font);

    // Icons are drawn with the palette's text colour, so redraw them.
    for (QWidget* window : QApplication::topLevelWidgets()) {
        refreshIcons(window);
    }
}

} // namespace cvat
