#pragma once

#include <QByteArray>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVariantMap>
#ifdef OMASIP_HAS_DBUS
#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QDBusVariant>
#endif

// One size of the icon as StatusNotifierItem sends it: (iiay), ARGB32 in
// network byte order.
struct SniIconPixmap {
    int width = 0;
    int height = 0;
    QByteArray bytes;
};
using SniIconPixmapList = QList<SniIconPixmap>;

// One entry of the tray menu as com.canonical.dbusmenu sends it: (ia{sv}av).
struct DBusMenuLayoutItem {
    int id = 0;
    QVariantMap properties;
    QList<DBusMenuLayoutItem> children;
};

// (ia{sv}): an entry's properties, for GetGroupProperties.
struct DBusMenuItemProperties {
    int id = 0;
    QVariantMap properties;
};

#ifdef OMASIP_HAS_DBUS
// (isvu): one event of EventGroup.
struct DBusMenuEvent {
    int id = 0;
    QString eventId;
    QDBusVariant data;
    uint timestamp = 0;
};
#endif

Q_DECLARE_METATYPE(SniIconPixmap)
Q_DECLARE_METATYPE(SniIconPixmapList)
Q_DECLARE_METATYPE(DBusMenuLayoutItem)
Q_DECLARE_METATYPE(DBusMenuItemProperties)
Q_DECLARE_METATYPE(QList<DBusMenuItemProperties>)
#ifdef OMASIP_HAS_DBUS
Q_DECLARE_METATYPE(DBusMenuEvent)
Q_DECLARE_METATYPE(QList<DBusMenuEvent>)

QDBusArgument &operator<<(QDBusArgument &argument, const SniIconPixmap &pixmap);
const QDBusArgument &operator>>(const QDBusArgument &argument, SniIconPixmap &pixmap);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuLayoutItem &item);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuLayoutItem &item);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuItemProperties &item);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuItemProperties &item);
QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuEvent &event);
const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuEvent &event);
#endif

// The menu behind the tray item, served at /MenuBar: show the window, set the
// active account's status, or quit.
class TrayMenu : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.canonical.dbusmenu")
    Q_PROPERTY(uint Version READ version)
    Q_PROPERTY(QString TextDirection READ textDirection)
    Q_PROPERTY(QString Status READ status)
    Q_PROPERTY(QStringList IconThemePath READ iconThemePath)

public:
    enum : int { RootId = 0, ShowId = 1, SeparatorId = 2, QuitId = 3, StatusId = 4, AvailableId = 5, OfflineId = 6 };

    using QObject::QObject;

    uint version() const { return 3; }
    QString textDirection() const;
    QString status() const { return QStringLiteral("normal"); }
    QStringList iconThemePath() const { return {}; }

    DBusMenuLayoutItem layout() const;
    // The active account and its registration state, which the Status
    // submenu checks; without an account it can't be picked.
    void setAccountStatus(bool hasAccount, const QString &state);
    // The labels changed language; hosts fetch the layout again.
    void refresh();
    // Runs a menu entry, as a click on it does; false for an unknown id.
    bool trigger(int id);

#ifdef OMASIP_HAS_DBUS
public slots:
    Q_SCRIPTABLE uint GetLayout(int parentId, int recursionDepth, const QStringList &propertyNames,
                                DBusMenuLayoutItem &layout);
    Q_SCRIPTABLE QList<DBusMenuItemProperties> GetGroupProperties(const QList<int> &ids,
                                                                  const QStringList &propertyNames);
    Q_SCRIPTABLE QDBusVariant GetProperty(int id, const QString &name);
    Q_SCRIPTABLE void Event(int id, const QString &eventId, const QDBusVariant &data, uint timestamp);
    Q_SCRIPTABLE QList<int> EventGroup(const QList<DBusMenuEvent> &events);
    Q_SCRIPTABLE bool AboutToShow(int id);
    Q_SCRIPTABLE QList<int> AboutToShowGroup(const QList<int> &ids, QList<int> &idErrors);
#endif

signals:
    Q_SCRIPTABLE void LayoutUpdated(uint revision, int parent);
    void showRequested();
    void quitRequested();
    // Available registers the active account, Offline unregisters it.
    void statusRequested(bool online);

private:
    uint m_revision = 1;
    bool m_hasAccount = false;
    QString m_accountState;
};

// Minimal StatusNotifierItem over D-Bus so Omasip integrates with Waybar and
// Omarchy's top bar without pulling in QtWidgets.
class TrayIcon : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category)
    Q_PROPERTY(QString Id READ id)
    Q_PROPERTY(QString Title READ title)
    Q_PROPERTY(QString Status READ status)
    Q_PROPERTY(QString IconName READ iconName)
    Q_PROPERTY(SniIconPixmapList IconPixmap READ iconPixmap)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu)
#ifdef OMASIP_HAS_DBUS
    Q_PROPERTY(QDBusObjectPath Menu READ menu)
#endif

public:
    // Tests pass exportOnBus false, so nothing shows up in the real tray.
    explicit TrayIcon(QObject *parent = nullptr, bool exportOnBus = true);
    ~TrayIcon() override;

    void setStatusText(const QString &status, const QString &tooltip);
    // Whether a tray host took the item, so closing the window can hide it.
    bool available() const { return m_available; }
    TrayMenu *trayMenu() { return &m_menu; }

    QString category() const { return QStringLiteral("Communications"); }
    QString id() const { return QStringLiteral("omasip"); }
    QString title() const { return m_title; }
    QString status() const { return m_status; }
    // Hosts look a name up in the icon theme they loaded when they started,
    // so an Omasip installed after the bar shows a missing icon there. The
    // pixmaps always work; the name only stands in when they couldn't be made.
    QString iconName() const { return m_pixmaps.isEmpty() ? QStringLiteral("omasip") : QString(); }
    SniIconPixmapList iconPixmap() const { return m_pixmaps; }
    bool itemIsMenu() const { return false; }
#ifdef OMASIP_HAS_DBUS
    QDBusObjectPath menu() const { return QDBusObjectPath(QStringLiteral("/MenuBar")); }
#endif

    // The compiled-in logo at the sizes bars draw tray icons at.
    static SniIconPixmapList renderPixmaps();

public slots:
    Q_SCRIPTABLE void Activate(int x, int y);
    Q_SCRIPTABLE void SecondaryActivate(int x, int y);
    Q_SCRIPTABLE void ContextMenu(int x, int y);

signals:
    void activateRequested();
    void quitRequested();
    void statusRequested(bool online);
    void availableChanged();
    Q_SCRIPTABLE void NewTitle();
    Q_SCRIPTABLE void NewStatus(const QString &status);

private:
    void registerWithWatcher();
    void setAvailable(bool available);

    TrayMenu m_menu;
    SniIconPixmapList m_pixmaps;
    QString m_serviceName;
    QString m_title = QStringLiteral("Omasip");
    QString m_status = QStringLiteral("Active");
    bool m_registered = false;
    bool m_available = false;
};
