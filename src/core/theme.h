#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>

class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(QString warning READ warning NOTIFY changed)
    Q_PROPERTY(bool usingFallback READ usingFallback NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)
    Q_PROPERTY(qreal textScale READ textScale WRITE setTextScale NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(QVariantMap syntaxColors READ syntaxColors NOTIFY changed)
    Q_PROPERTY(QVariantMap paletteColors READ paletteColors NOTIFY changed)

    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor darkBackground READ darkBackground NOTIFY changed)
    Q_PROPERTY(QColor secondaryForeground READ secondaryForeground NOTIFY changed)
    Q_PROPERTY(QColor surface READ surface NOTIFY changed)
    Q_PROPERTY(QColor surfaceAlt READ surfaceAlt NOTIFY changed)
    Q_PROPERTY(QColor border READ border NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QColor brightForeground READ brightForeground NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    Q_PROPERTY(QColor selectionForeground READ selectionForeground NOTIFY changed)
    Q_PROPERTY(QColor red READ red NOTIFY changed)
    Q_PROPERTY(QColor yellow READ yellow NOTIFY changed)
    Q_PROPERTY(QColor orange READ orange NOTIFY changed)
    Q_PROPERTY(QColor green READ green NOTIFY changed)
    Q_PROPERTY(QColor cyan READ cyan NOTIFY changed)
    Q_PROPERTY(QColor blue READ blue NOTIFY changed)
    Q_PROPERTY(QColor magenta READ magenta NOTIFY changed)
    Q_PROPERTY(QColor added READ added NOTIFY changed)
    Q_PROPERTY(QColor modified READ modified NOTIFY changed)
    Q_PROPERTY(QColor deleted READ deleted NOTIFY changed)
    Q_PROPERTY(QColor conflict READ conflict NOTIFY changed)
    Q_PROPERTY(QColor untracked READ untracked NOTIFY changed)

public:
    explicit Theme(const QString &themePath = QString(), QObject *parent = nullptr);

    QString name() const { return m_name; }
    QString source() const { return m_source; }
    QString warning() const { return m_warning; }
    bool usingFallback() const { return m_usingFallback; }
    bool light() const { return m_light; }
    int textSize() const { return qBound(8, qRound(12.0 * m_textScale), 48); }
    qreal textScale() const { return m_textScale; }
    void setTextScale(qreal scale);
    int radius() const { return 0; }
    QVariantMap syntaxColors() const;
    QVariantMap paletteColors() const;

    QColor background() const { return role(QStringLiteral("background")); }
    QColor darkBackground() const { return role(QStringLiteral("surface")); }
    QColor secondaryForeground() const;
    QColor surface() const { return role(QStringLiteral("surface")); }
    QColor surfaceAlt() const { return role(QStringLiteral("surface_alt")); }
    QColor border() const { return role(QStringLiteral("border")); }
    QColor foreground() const { return role(QStringLiteral("foreground")); }
    QColor brightForeground() const { return role(QStringLiteral("bright_foreground")); }
    QColor muted() const { return role(QStringLiteral("muted")); }
    QColor accent() const { return role(QStringLiteral("accent")); }
    QColor accentForeground() const { return role(QStringLiteral("accent_foreground")); }
    QColor selection() const { return role(QStringLiteral("selection")); }
    QColor selectionForeground() const { return role(QStringLiteral("selection_foreground")); }
    QColor red() const { return role(QStringLiteral("red")); }
    QColor yellow() const { return role(QStringLiteral("yellow")); }
    QColor orange() const { return role(QStringLiteral("orange")); }
    QColor green() const { return role(QStringLiteral("green")); }
    QColor cyan() const { return role(QStringLiteral("cyan")); }
    QColor blue() const { return role(QStringLiteral("blue")); }
    QColor magenta() const { return role(QStringLiteral("magenta")); }
    QColor added() const { return role(QStringLiteral("git.added")); }
    QColor modified() const { return role(QStringLiteral("git.modified")); }
    QColor deleted() const { return role(QStringLiteral("git.deleted")); }
    QColor conflict() const { return role(QStringLiteral("git.conflict")); }
    QColor untracked() const { return role(QStringLiteral("git.untracked")); }

    Q_INVOKABLE QColor role(const QString &key) const;
    Q_INVOKABLE QColor tint(const QColor &color, qreal alpha) const;
    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    void rearmWatch();

    QString m_themePath;
    QHash<QString, QColor> m_roles;
    QString m_name;
    QString m_source;
    QString m_warning;
    bool m_usingFallback = true;
    bool m_light = false;
    qreal m_textScale = 1.0;

    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
