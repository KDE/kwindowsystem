/*
    SPDX-FileCopyrightText: 2015 Martin Gräßlin <mgraesslin@kde.org>
    SPDX-FileCopyrightText: 2023 Kai Uwe Broulik <kde@broulik.de>

    SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
*/
#include "windowsystem.h"
#include "helpers.h"
#include "logging.h"
#include "waylandxdgactivationv1_p.h"
#include "waylandxdgdialogv1_p.h"
#include "waylandxdgforeignv2_p.h"
#include "waylandxdgsessionv1_p.h"
#include "waylandxdgtopleveltagv1_p.h"

#include <KWaylandExtras>
#include <KWindowSystem>

#include "qwayland-plasma-window-management.h"
#include <QEvent>
#include <QGuiApplication>
#include <QLibraryInfo>
#include <QPixmap>
#include <QPoint>
#include <QString>
#include <QTimer>
#include <QVersionNumber>
#include <QWaylandClientExtensionTemplate>
#include <QWindow>
#include <qpa/qplatformwindow_p.h>

constexpr const char *c_kdeXdgForeignExportedProperty("_kde_xdg_foreign_exported_v2");
constexpr const char *c_kdeXdgForeignImportedProperty("_kde_xdg_foreign_imported_v2");
constexpr const char *c_kdeXdgForeignPendingHandleProperty("_kde_xdg_foreign_pending_handle");
constexpr const char *c_kdeXdgToplevelTagCookieName("_kde_xdg_toplevel_tag_cookie");
constexpr const char *c_kdeXdgSessionCookieName("_kde_xdg_session_cookie");
constexpr const char *c_kdeXdgToplevelDescriptionCookieName("_kde_xdg_toplevel_description_cookie");
constexpr const char *c_xdgActivationTokenEnv("XDG_ACTIVATION_TOKEN");

class WindowManagement : public QWaylandClientExtensionTemplate<WindowManagement>, public QtWayland::org_kde_plasma_window_management
{
public:
    WindowManagement()
        : QWaylandClientExtensionTemplate<WindowManagement>(17)
    {
    }

    void org_kde_plasma_window_management_show_desktop_changed(uint32_t state) override
    {
        showingDesktop = state == show_desktop_enabled;
        Q_EMIT KWindowSystem::self()->showingDesktopChanged(showingDesktop);
    }

    bool showingDesktop = false;
};

WindowSystem::WindowSystem()
{
    m_windowManagement = new WindowManagement;
}

WindowSystem::~WindowSystem()
{
    delete m_windowManagement;
}

void WindowSystem::activateWindow(QWindow *win, long int time)
{
    Q_UNUSED(time);
    auto s = surfaceForWindow(win);
    if (!s) {
        return;
    }
    WaylandXdgActivationV1 *activation = WaylandXdgActivationV1::self();
    if (!activation->isActive()) {
        return;
    }
    activation->activate(consumeCurrentActivationToken(), s);
}

#if KWINDOWSYSTEM_BUILD_DEPRECATED_SINCE(6, 19)
void WindowSystem::requestToken(QWindow *window, uint32_t serial, const QString &app_id)
{
    if (window) {
        window->create();
    }
    wl_surface *wlSurface = surfaceForWindow(window);

    WaylandXdgActivationV1 *activation = WaylandXdgActivationV1::self();
    if (!activation->isActive()) {
        // Ensure that xdgActivationTokenArrived is always emitted asynchronously
        QTimer::singleShot(0, [serial] {
            Q_EMIT KWaylandExtras::self()->xdgActivationTokenArrived(serial, {});
        });
        return;
    }

    auto waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    auto seat = waylandApp ? waylandApp->lastInputSeat() : nullptr;
    auto tokenReq = activation->requestXdgActivationToken(seat, wlSurface, serial, app_id);
    connect(tokenReq, &WaylandXdgActivationTokenV1::done, KWindowSystem::self(), [serial](const QString &token) {
        Q_EMIT KWaylandExtras::self()->xdgActivationTokenArrived(serial, token);
    });
}
#endif

void WindowSystem::setCurrentToken(const QString &token)
{
    qputenv(c_xdgActivationTokenEnv, token.toUtf8());
}

quint32 WindowSystem::lastInputSerial(QWindow *window)
{
    Q_UNUSED(window)
    if (auto waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
        return waylandApp->lastInputSerial();
    }
    return 0;
}

void WindowSystem::setShowingDesktop(bool showing)
{
    if (!m_windowManagement->isActive()) {
        return;
    }
    m_windowManagement->show_desktop(showing ? WindowManagement::show_desktop_enabled : WindowManagement::show_desktop_disabled);
}

bool WindowSystem::showingDesktop()
{
    if (!m_windowManagement->isActive()) {
        return false;
    }
    return m_windowManagement->showingDesktop;
}

#if KWINDOWSYSTEM_BUILD_DEPRECATED_SINCE(6, 28)
void WindowSystem::exportWindow(QWindow *window)
{
    if (!window) {
        return;
    }
    exportToplevel(window).then(window, [window](const QString &handle) {
        QMetaObject::invokeMethod(KWaylandExtras::self(), &KWaylandExtras::windowExported, Qt::QueuedConnection, window, handle);
    });
}
#endif

QFuture<QString> WindowSystem::exportToplevel(QWindow *window)
{
    if (!window) {
        return QtFuture::makeReadyValueFuture(QString());
    }

    window->create();

    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return QtFuture::makeReadyValueFuture(QString());
    }

    auto &exporter = WaylandXdgForeignExporterV2::self();
    if (!exporter.isActive()) {
        return QtFuture::makeReadyValueFuture(QString());
    }

    WaylandXdgForeignExportedV2 *exported = waylandWindow->property(c_kdeXdgForeignExportedProperty).value<WaylandXdgForeignExportedV2 *>();
    if (!exported) {
        if (!xdgToplevelForWindow(window)) {
            qCWarning(KWAYLAND_KWS) << window << "is not an XDG toplevel, cannot export";
            return QtFuture::makeReadyValueFuture(QString());
        }

        exported = exporter.exportToplevel(surfaceForWindow(window));
        exported->setParent(waylandWindow);

        waylandWindow->setProperty(c_kdeXdgForeignExportedProperty, QVariant::fromValue(exported));
        connect(exported, &QObject::destroyed, waylandWindow, [waylandWindow] {
            waylandWindow->setProperty(c_kdeXdgForeignExportedProperty, QVariant());
        });
    }

    if (!exported->handle().isEmpty()) {
        return QtFuture::makeReadyValueFuture(exported->handle());
    }

    QPromise<QString> promise;
    promise.start();
    auto future = promise.future();

    connect(exported, &WaylandXdgForeignExportedV2::handleReceived, exported, [p = std::move(promise)](const QString &handle) mutable {
        p.addResult(handle);
        p.finish();
    });

    return future;
}
#if KWINDOWSYSTEM_BUILD_DEPRECATED_SINCE(6, 28)
void WindowSystem::unexportWindow(QWindow *window)
{
    unexportToplevel(window);
}
#endif

void WindowSystem::unexportToplevel(QWindow *window)
{
    auto waylandWindow = window ? window->nativeInterface<QNativeInterface::Private::QWaylandWindow>() : nullptr;
    if (!waylandWindow) {
        return;
    }

    WaylandXdgForeignExportedV2 *exported = waylandWindow->property(c_kdeXdgForeignExportedProperty).value<WaylandXdgForeignExportedV2 *>();
    delete exported;
    Q_ASSERT(!waylandWindow->property(c_kdeXdgForeignExportedProperty).isValid());
}

void WindowSystem::setMainWindow(QWindow *window, const QString &handle)
{
    if (!window) {
        return;
    }

    window->create();
    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return;
    }

    // We want to use QObject::property(char*) and use dynamic properties on the object rather than
    // call QWaylandWindow::property(QString) and send it around.
    auto *imported = waylandWindow->property(c_kdeXdgForeignImportedProperty).value<WaylandXdgForeignImportedV2 *>();
    // Window already parented with a different handle? Delete imported so we import the new one later.
    if (imported && imported->handle() != handle) {
        delete imported;
        imported = nullptr;
        Q_ASSERT(!waylandWindow->property(c_kdeXdgForeignImportedProperty).isValid());
    }

    // Don't bother.
    if (handle.isEmpty()) {
        return;
    }

    if (window->isExposed()) {
        doSetMainWindow(window, handle);
    } else {
        // check if surface role has been created already
        if (waylandWindow->surfaceRole<xdg_toplevel>()) {
            doSetMainWindow(window, handle);
        }
        // if not wait for it
        else {
            connect(waylandWindow, &QNativeInterface::Private::QWaylandWindow::surfaceRoleCreated, window, [window, handle] {
                doSetMainWindow(window, handle);
            });
        }
    }
}

void WindowSystem::doSetMainWindow(QWindow *window, const QString &handle)
{
    Q_ASSERT(window);
    Q_ASSERT(!handle.isEmpty());

    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return;
    }

    // we can only attach to a toplevel
    if (!waylandWindow->surfaceRole<xdg_toplevel>()) {
        return;
    }

    auto &importer = WaylandXdgForeignImporterV2::self();
    if (!importer.isActive()) {
        return;
    }

    Q_ASSERT(!waylandWindow->property(c_kdeXdgForeignImportedProperty).isValid());

    WaylandXdgForeignImportedV2 *imported = importer.importToplevel(handle);
    imported->set_parent_of(surfaceForWindow(window)); // foreign parent.
    imported->setParent(waylandWindow); // memory owner.

    waylandWindow->setProperty(c_kdeXdgForeignImportedProperty, QVariant::fromValue(imported));
    connect(imported, &QObject::destroyed, waylandWindow, [waylandWindow] {
        waylandWindow->setProperty(c_kdeXdgForeignImportedProperty, QVariant());
    });

    // Before Qt 6.10, Qt sets XDG Dialog modal only when it has a transient parent.
    if (QLibraryInfo::version() < QVersionNumber(6, 10, 0)) {
        auto *oldDialog = waylandWindow->findChild<WaylandXdgDialogV1 *>();
        if (window->modality() != Qt::NonModal && !oldDialog) {
            auto &xdgDialog = WaylandXdgDialogWmV1::self();
            if (xdgDialog.isActive()) {
                if (auto *xdgToplevel = xdgToplevelForWindow(window)) {
                    auto *dialog = xdgDialog.getDialog(xdgToplevel);
                    dialog->set_modal();
                    dialog->setParent(waylandWindow);
                }
            }
        } else {
            delete oldDialog;
        }
    }
}

QString WindowSystem::consumeCurrentActivationToken()
{
    const auto token = qEnvironmentVariable(c_xdgActivationTokenEnv);
    qunsetenv(c_xdgActivationTokenEnv);
    return token;
}

QFuture<QString> WindowSystem::xdgActivationToken(QWindow *window, uint32_t serial, const QString &appId)
{
    WaylandXdgActivationV1 *activation = WaylandXdgActivationV1::self();
    if (!activation->isActive()) {
        return QtFuture::makeReadyValueFuture(QString());
    }

    auto waylandApp = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!waylandApp) {
        return QtFuture::makeReadyValueFuture(QString());
    }

    if (window) {
        window->create();
    }
    wl_surface *wlSurface = surfaceForWindow(window);

    auto token = activation->requestXdgActivationToken(waylandApp->lastInputSeat(), wlSurface, serial, appId);
    return token->future();
}

void WindowSystem::startSession(int reason, const QString &sessionId)
{
    auto manager = WaylandXdgSessionManagerV1::self();
    if (!manager->isActive()) {
        return; // a compositor without the protocol: the app keeps its own restore, as before
    }
    m_session.reset(new WaylandXdgSessionV1(manager->get_session(reason, sessionId), sessionId));
    connect(m_session.get(), &WaylandXdgSessionV1::sessionIdChanged, this, [](const QString &id) {
        Q_EMIT KWaylandExtras::self()->sessionIdChanged(id);
    });
    // A restored session keeps the id that was asked for, so nothing changed and nothing is emitted.
}

QString WindowSystem::sessionId() const
{
    return m_session ? m_session->sessionId() : QString();
}

void WindowSystem::addWindowToSession(QWindow *window, const QString &name)
{
    joinSession(window, name, false);
}

void WindowSystem::restoreWindowFromSession(QWindow *window, const QString &name)
{
    joinSession(window, name, true);
}

void WindowSystem::removeWindowFromSession(const QString &name)
{
    if (m_session) {
        m_session->remove_toplevel(name);
    }
}

// The compositor only applies state to a toplevel that asks before its first commit, so the window
// is created here, which makes the role, and the request goes out while the window is still unmapped.
// A role made again later (a hidden and shown window) gets the request again, but a compositor is
// free to ignore that one.
void WindowSystem::joinSession(QWindow *window, const QString &name, bool restore)
{
    Q_ASSERT(window);
    if (!m_session) {
        return;
    }

    window->create();
    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return;
    }

    delete window->findChild<QObject *>(c_kdeXdgSessionCookieName, Qt::FindDirectChildrenOnly);
    auto cookie = new QObject(window);
    cookie->setObjectName(c_kdeXdgSessionCookieName);

    auto join = [this, window, name, restore, waylandWindow, cookie] {
        auto xdgToplevel = waylandWindow->surfaceRole<xdg_toplevel>();
        if (!xdgToplevel) {
            return;
        }
        auto toplevelSession = restore ? m_session->restore_toplevel(xdgToplevel, name) : m_session->add_toplevel(xdgToplevel, name);
        auto session = new WaylandXdgToplevelSessionV1(toplevelSession, cookie);
        connect(session, &WaylandXdgToplevelSessionV1::restored, KWaylandExtras::self(), [window, name] {
            Q_EMIT KWaylandExtras::self()->windowRestoredFromSession(window, name);
        });
    };

    join();
    connect(waylandWindow, &QNativeInterface::Private::QWaylandWindow::surfaceRoleCreated, cookie, join);
}

void WindowSystem::setXdgToplevelTag(QWindow *window, const QString &tag)
{
    Q_ASSERT(window);

    window->create();
    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return;
    }

    delete window->findChild<QObject *>(c_kdeXdgToplevelTagCookieName, Qt::FindDirectChildrenOnly);

    auto cookie = new QObject(window);
    cookie->setObjectName(c_kdeXdgToplevelTagCookieName);

    auto tryAssignTag = [waylandWindow, tag]() {
        auto manager = WaylandXdgToplevelTagManagerV1::self();
        if (!manager->isActive()) {
            return;
        }
        if (auto xdgToplevel = waylandWindow->surfaceRole<xdg_toplevel>()) {
            manager->set_toplevel_tag(xdgToplevel, tag);
        }
    };

    tryAssignTag();
    connect(waylandWindow, &QNativeInterface::Private::QWaylandWindow::surfaceRoleCreated, cookie, tryAssignTag);
}

void WindowSystem::setXdgToplevelDescription(QWindow *window, const QString &description)
{
    Q_ASSERT(window);

    window->create();
    auto waylandWindow = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!waylandWindow) {
        return;
    }

    delete window->findChild<QObject *>(c_kdeXdgToplevelDescriptionCookieName, Qt::FindDirectChildrenOnly);

    auto cookie = new QObject(window);
    cookie->setObjectName(c_kdeXdgToplevelDescriptionCookieName);

    auto tryAssignDescription = [waylandWindow, description]() {
        auto manager = WaylandXdgToplevelTagManagerV1::self();
        if (!manager->isActive()) {
            return;
        }
        if (auto xdgToplevel = waylandWindow->surfaceRole<xdg_toplevel>()) {
            manager->set_toplevel_description(xdgToplevel, description);
        }
    };

    tryAssignDescription();
    connect(waylandWindow, &QNativeInterface::Private::QWaylandWindow::surfaceRoleCreated, cookie, tryAssignDescription);
}

#include "moc_windowsystem.cpp"
