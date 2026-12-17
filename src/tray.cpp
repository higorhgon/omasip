#include "tray.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <functional>
#ifdef OMASIP_HAS_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#endif

#ifdef OMASIP_HAS_DBUS
static const char *WatcherService = "org.kde.StatusNotifierWatcher";

QDBusArgument &operator<<(QDBusArgument &argument, const SniIconPixmap &pixmap) {
    argument.beginStructure();
    argument << pixmap.width << pixmap.height << pixmap.bytes;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, SniIconPixmap &pixmap) {
    argument.beginStructure();
    argument >> pixmap.width >> pixmap.height >> pixmap.bytes;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuLayoutItem &item) {
    argument.beginStructure();
    argument << item.id << item.properties;
    argument.beginArray(qMetaTypeId<QDBusVariant>());
    for (const DBusMenuLayoutItem &child : item.children)
        argument << QDBusVariant(QVariant::fromValue(child));
    argument.endArray();
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuLayoutItem &item) {
    argument.beginStructure();
    argument >> item.id >> item.properties;
    argument.beginArray();
    item.children.clear();
    while (!argument.atEnd()) {
        QDBusVariant child;
        argument >> child;
        item.children << qdbus_cast<DBusMenuLayoutItem>(child.variant());
    }
    argument.endArray();
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuItemProperties &item) {
    argument.beginStructure();
    argument << item.id << item.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuItemProperties &item) {
    argument.beginStructure();
    argument >> item.id >> item.properties;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const DBusMenuEvent &event) {
    argument.beginStructure();
    argument << event.id << event.eventId << event.data << event.timestamp;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, DBusMenuEvent &event) {
    argument.beginStructure();
    argument >> event.id >> event.eventId >> event.data >> event.timestamp;
    argument.endStructure();
    return argument;
}
#endif

QString TrayMenu::textDirection() const {
    return QGuiApplication::layoutDirection() == Qt::RightToLeft ? QStringLiteral("rtl") : QStringLiteral("ltr");
}

DBusMenuLayoutItem TrayMenu::layout() const {
    auto entry = [](int id, const QString &label) {
        return DBusMenuLayoutItem{id, {{"label", label}, {"enabled", true}, {"visible", true}}, {}};
    };
    // The same two states as the window's status switcher.
    const bool online = m_accountState == QLatin1String("registered") || m_accountState == QLatin1String("registering");
    const bool offline = m_accountState == QLatin1String("unregistered") || m_accountState == QLatin1String("failed");
    auto choice = [&](int id, const QString &label, bool checked) {
        DBusMenuLayoutItem item = entry(id, label);
        item.properties.insert("toggle-type", "radio");
        item.properties.insert("toggle-state", checked ? 1 : 0);
        item.properties.insert("enabled", m_hasAccount);
        return item;
    };
    DBusMenuLayoutItem status = entry(StatusId, tr("Status"));
    status.properties.insert("children-display", "submenu");
    status.children << choice(AvailableId, tr("Available"), m_hasAccount && online)
                    << choice(OfflineId, tr("Offline"), m_hasAccount && offline);

    DBusMenuLayoutItem separator{SeparatorId, {{"type", "separator"}, {"visible", true}}, {}};
    DBusMenuLayoutItem root{RootId, {{"children-display", "submenu"}}, {}};
    root.children << entry(ShowId, tr("Show Omasip")) << status << separator << entry(QuitId, tr("Quit Omasip"));
    return root;
}

void TrayMenu::setAccountStatus(bool hasAccount, const QString &state) {
    if (hasAccount == m_hasAccount && state == m_accountState)
        return;
    m_hasAccount = hasAccount;
    m_accountState = state;
    refresh();
}

void TrayMenu::refresh() {
    emit LayoutUpdated(++m_revision, RootId);
}

bool TrayMenu::trigger(int id) {
    if (id == ShowId)
        emit showRequested();
    else if (id == QuitId)
        emit quitRequested();
    else if ((id == AvailableId || id == OfflineId) && m_hasAccount)
        emit statusRequested(id == AvailableId);
    else
        return false;
    return true;
}

#ifdef OMASIP_HAS_DBUS
static const DBusMenuLayoutItem *findItem(const DBusMenuLayoutItem &item, int id) {
    if (item.id == id)
        return &item;
    for (const DBusMenuLayoutItem &child : item.children)
        if (const DBusMenuLayoutItem *found = findItem(child, id))
            return found;
    return nullptr;
}

static DBusMenuLayoutItem pruned(const DBusMenuLayoutItem &item, int depth, const QStringList &names) {
    DBusMenuLayoutItem copy{item.id, {}, {}};
    for (auto it = item.properties.begin(); it != item.properties.end(); ++it)
        if (names.isEmpty() || names.contains(it.key()))
            copy.properties.insert(it.key(), it.value());
    // A depth of -1 means the whole tree.
    if (depth != 0)
        for (const DBusMenuLayoutItem &child : item.children)
            copy.children << pruned(child, depth < 0 ? -1 : depth - 1, names);
    return copy;
}

uint TrayMenu::GetLayout(int parentId, int recursionDepth, const QStringList &propertyNames,
                         DBusMenuLayoutItem &result) {
    const DBusMenuLayoutItem root = layout();
    const DBusMenuLayoutItem *parent = findItem(root, parentId);
    result = parent ? pruned(*parent, recursionDepth, propertyNames) : DBusMenuLayoutItem{parentId, {}, {}};
    return m_revision;
}

QList<DBusMenuItemProperties> TrayMenu::GetGroupProperties(const QList<int> &ids, const QStringList &propertyNames) {
    const DBusMenuLayoutItem root = layout();
    QList<DBusMenuItemProperties> result;
    std::function<void(const DBusMenuLayoutItem &)> collect = [&](const DBusMenuLayoutItem &item) {
        if (ids.isEmpty() || ids.contains(item.id))
            result << DBusMenuItemProperties{item.id, pruned(item, 0, propertyNames).properties};
        for (const DBusMenuLayoutItem &child : item.children)
            collect(child);
    };
    collect(root);
    return result;
}

QDBusVariant TrayMenu::GetProperty(int id, const QString &name) {
    const DBusMenuLayoutItem root = layout();
    const DBusMenuLayoutItem *item = findItem(root, id);
    return QDBusVariant(item ? item->properties.value(name) : QVariant());
}

void TrayMenu::Event(int id, const QString &eventId, const QDBusVariant &, uint) {
    if (eventId == QLatin1String("clicked"))
        trigger(id);
}

QList<int> TrayMenu::EventGroup(const QList<DBusMenuEvent> &events) {
    QList<int> errors;
    for (const DBusMenuEvent &event : events)
        if (event.eventId == QLatin1String("clicked") && !trigger(event.id))
            errors << event.id;
    return errors;
}

bool TrayMenu::AboutToShow(int) {
    return false;
}

QList<int> TrayMenu::AboutToShowGroup(const QList<int> &, QList<int> &idErrors) {
    idErrors.clear();
    return {};
}
#endif

SniIconPixmapList TrayIcon::renderPixmaps() {
    SniIconPixmapList pixmaps;
    for (const int size : {16, 22, 24, 32, 48, 64, 128}) {
        QImageReader reader(QStringLiteral(":/omasip.svg"));
        reader.setScaledSize(QSize(size, size));
        const QImage image = reader.read().convertToFormat(QImage::Format_ARGB32);
        if (image.isNull())
            return {};
        SniIconPixmap pixmap{size, size, {}};
        pixmap.bytes.reserve(size * size * 4);
        for (int y = 0; y < size; ++y) {
            const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
            for (int x = 0; x < size; ++x) {
                const QRgb pixel = line[x];
                pixmap.bytes.append(char(qAlpha(pixel)));
                pixmap.bytes.append(char(qRed(pixel)));
                pixmap.bytes.append(char(qGreen(pixel)));
                pixmap.bytes.append(char(qBlue(pixel)));
            }
        }
        pixmaps << pixmap;
    }
    return pixmaps;
}

TrayIcon::TrayIcon(QObject *parent, bool exportOnBus)
    : QObject(parent),
      m_pixmaps(renderPixmaps()),
      m_serviceName(QStringLiteral("org.kde.StatusNotifierItem-%1-1").arg(QCoreApplication::applicationPid())) {
    connect(&m_menu, &TrayMenu::showRequested, this, &TrayIcon::activateRequested);
    connect(&m_menu, &TrayMenu::quitRequested, this, &TrayIcon::quitRequested);
    connect(&m_menu, &TrayMenu::statusRequested, this, &TrayIcon::statusRequested);
#ifdef OMASIP_HAS_DBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!exportOnBus || !bus.isConnected())
        return;
    qDBusRegisterMetaType<SniIconPixmap>();
    qDBusRegisterMetaType<SniIconPixmapList>();
    qDBusRegisterMetaType<DBusMenuLayoutItem>();
    qDBusRegisterMetaType<DBusMenuItemProperties>();
    qDBusRegisterMetaType<QList<DBusMenuItemProperties>>();
    qDBusRegisterMetaType<DBusMenuEvent>();
    qDBusRegisterMetaType<QList<DBusMenuEvent>>();
    const auto options = QDBusConnection::ExportAllProperties | QDBusConnection::ExportScriptableSlots
                         | QDBusConnection::ExportScriptableSignals;
    if (!bus.registerObject(QStringLiteral("/StatusNotifierItem"), this, options)
        || !bus.registerObject(QStringLiteral("/MenuBar"), &m_menu, options)
        || !bus.registerService(m_serviceName))
        return;
    m_registered = true;

    // The bar can restart (a theme or config change), and its watcher forgets
    // every item, so register again whenever it comes back.
    auto *watcher = new QDBusServiceWatcher(QString::fromLatin1(WatcherService), bus,
                                            QDBusServiceWatcher::WatchForRegistration
                                                | QDBusServiceWatcher::WatchForUnregistration,
                                            this);
    connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, &TrayIcon::registerWithWatcher);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { setAvailable(false); });
    registerWithWatcher();
#else
    Q_UNUSED(exportOnBus)
#endif
}

TrayIcon::~TrayIcon() {
#ifdef OMASIP_HAS_DBUS
    if (!m_registered)
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.unregisterObject(QStringLiteral("/StatusNotifierItem"));
    bus.unregisterObject(QStringLiteral("/MenuBar"));
    bus.unregisterService(m_serviceName);
#endif
}

void TrayIcon::setStatusText(const QString &status, const QString &tooltip) {
    if (m_status != status) {
        m_status = status;
        emit NewStatus(m_status);
    }
    if (!tooltip.isEmpty() && m_title != tooltip) {
        m_title = tooltip;
        emit NewTitle();
    }
}

void TrayIcon::Activate(int, int) {
    emit activateRequested();
}

void TrayIcon::SecondaryActivate(int, int) {
    emit activateRequested();
}

void TrayIcon::ContextMenu(int, int) {
    // Hosts draw the menu from /MenuBar themselves.
}

void TrayIcon::registerWithWatcher() {
#ifdef OMASIP_HAS_DBUS
    QDBusMessage call = QDBusMessage::createMethodCall(
        QString::fromLatin1(WatcherService), QStringLiteral("/StatusNotifierWatcher"),
        QString::fromLatin1(WatcherService), QStringLiteral("RegisterStatusNotifierItem"));
    call << m_serviceName;
    auto *pending = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(pending, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *pending) {
        setAvailable(!pending->isError());
        pending->deleteLater();
    });
#endif
}

void TrayIcon::setAvailable(bool available) {
    if (available == m_available)
        return;
    m_available = available;
    emit availableChanged();
}
