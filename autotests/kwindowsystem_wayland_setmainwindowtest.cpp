/*
    SPDX-FileCopyrightText: 2027 Méven Car <meven@kde.org>

    SPDX-License-Identifier: LGPL-2.1-or-later
*/

#include <KWindowSystem>

#include <QGuiApplication>
#include <QMutex>
#include <QTest>
#include <QThread>
#include <QWindow>
#include <qpa/qplatformwindow_p.h>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>

#include <sys/socket.h>
#include <wayland-client-core.h>
#include <wayland-server-core.h>

#include "qwayland-server-wayland.h"
#include "qwayland-server-xdg-foreign-unstable-v2.h"
#include "qwayland-server-xdg-shell.h"

struct xdg_toplevel;

// What the compositor knows about the only window of the test.
struct State {
    QMutex mutex;
    wl_resource *toplevelSurface = nullptr;
    QString parent;
    int importRequests = 0;
    int importedCount = 0;
};

class Region : public QtWaylandServer::wl_region
{
public:
    using wl_region::wl_region;

protected:
    void region_destroy_resource(Resource *) override
    {
        delete this;
    }
    void region_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
};

class Surface : public QtWaylandServer::wl_surface
{
public:
    using wl_surface::wl_surface;

    std::function<void()> onCommit;

protected:
    void surface_destroy_resource(Resource *) override
    {
        delete this;
    }
    void surface_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
    void surface_commit(Resource *) override
    {
        if (auto callback = std::exchange(onCommit, nullptr)) {
            callback();
        }
    }
};

class Compositor : public QtWaylandServer::wl_compositor
{
public:
    using wl_compositor::wl_compositor;

protected:
    void compositor_create_surface(Resource *resource, uint32_t id) override
    {
        new Surface(resource->client(), id, resource->version());
    }
    void compositor_create_region(Resource *resource, uint32_t id) override
    {
        new Region(resource->client(), id, resource->version());
    }
};

class Output : public QtWaylandServer::wl_output
{
public:
    using wl_output::wl_output;

protected:
    void output_bind_resource(Resource *resource) override
    {
        send_geometry(resource->handle, 0, 0, 0, 0, subpixel_unknown, QString(), QString(), transform_normal);
        send_mode(resource->handle, mode_current, 1920, 1080, 60000);
        send_done(resource->handle);
    }
};

class XdgToplevel : public QtWaylandServer::xdg_toplevel
{
public:
    XdgToplevel(State *state, wl_client *client, int id, int version)
        : xdg_toplevel(client, id, version)
        , m_state(state)
    {
    }

protected:
    void xdg_toplevel_destroy_resource(Resource *) override
    {
        {
            QMutexLocker locker(&m_state->mutex);
            m_state->toplevelSurface = nullptr;
            m_state->parent.clear();
        }
        delete this;
    }
    void xdg_toplevel_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }

private:
    State *const m_state;
};

class XdgSurface : public QtWaylandServer::xdg_surface
{
public:
    XdgSurface(State *state, wl_resource *surface, wl_client *client, int id, int version)
        : xdg_surface(client, id, version)
        , m_state(state)
        , m_surface(surface)
    {
    }

protected:
    void xdg_surface_destroy_resource(Resource *) override
    {
        delete this;
    }
    void xdg_surface_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
    void xdg_surface_get_toplevel(Resource *resource, uint32_t id) override
    {
        auto toplevel = new XdgToplevel(m_state, resource->client(), id, resource->version());
        {
            QMutexLocker locker(&m_state->mutex);
            m_state->toplevelSurface = m_surface;
        }
        // The initial commit is answered with the first configure event.
        auto surface = static_cast<Surface *>(Surface::Resource::fromResource(m_surface)->object());
        surface->onCommit = [this, toplevel] {
            toplevel->send_configure(0, 0, QByteArray());
            send_configure(1);
        };
    }

private:
    State *const m_state;
    wl_resource *const m_surface;
};

class XdgWmBase : public QtWaylandServer::xdg_wm_base
{
public:
    XdgWmBase(State *state, wl_display *display)
        : xdg_wm_base(display, 1)
        , m_state(state)
    {
    }

protected:
    void xdg_wm_base_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
    void xdg_wm_base_get_xdg_surface(Resource *resource, uint32_t id, wl_resource *surface) override
    {
        new XdgSurface(m_state, surface, resource->client(), id, resource->version());
    }

private:
    State *const m_state;
};

class Imported : public QtWaylandServer::zxdg_imported_v2
{
public:
    Imported(State *state, const QString &handle, wl_client *client, int id, int version)
        : zxdg_imported_v2(client, id, version)
        , m_state(state)
        , m_handle(handle)
    {
    }

protected:
    void zxdg_imported_v2_destroy_resource(Resource *) override
    {
        {
            QMutexLocker locker(&m_state->mutex);
            --m_state->importedCount;
            if (m_state->parent == m_handle) {
                m_state->parent.clear();
            }
        }
        delete this;
    }
    void zxdg_imported_v2_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
    void zxdg_imported_v2_set_parent_of(Resource *resource, wl_resource *surface) override
    {
        QMutexLocker locker(&m_state->mutex);
        if (surface != m_state->toplevelSurface) {
            wl_resource_post_error(resource->handle, error_invalid_surface, "surface is not an xdg_toplevel");
            return;
        }
        m_state->parent = m_handle;
    }

private:
    State *const m_state;
    const QString m_handle;
};

class Importer : public QtWaylandServer::zxdg_importer_v2
{
public:
    Importer(State *state, wl_display *display)
        : zxdg_importer_v2(display, 1)
        , m_state(state)
    {
    }

protected:
    void zxdg_importer_v2_destroy(Resource *resource) override
    {
        wl_resource_destroy(resource->handle);
    }
    void zxdg_importer_v2_import_toplevel(Resource *resource, uint32_t id, const QString &handle) override
    {
        new Imported(m_state, handle, resource->client(), id, resource->version());
        QMutexLocker locker(&m_state->mutex);
        ++m_state->importRequests;
        ++m_state->importedCount;
    }

private:
    State *const m_state;
};

// A compositor with only the globals needed to show a window and to set its parent.
class MockCompositor
{
public:
    MockCompositor()
        : m_display(wl_display_create())
        , m_compositor(m_display, 4)
        , m_output(m_display, 2)
        , m_xdgWmBase(&state, m_display)
        , m_importer(&state, m_display)
    {
        wl_display_init_shm(m_display);

        int fds[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
            qFatal("Could not create the Wayland socket");
        }
        wl_client_create(m_display, fds[0]);
        qputenv("WAYLAND_SOCKET", QByteArray::number(fds[1]));

        m_thread.reset(QThread::create([this] {
            while (!m_quit) {
                wl_display_flush_clients(m_display);
                wl_event_loop_dispatch(wl_display_get_event_loop(m_display), 50);
            }
        }));
        m_thread->start();
    }

    ~MockCompositor()
    {
        m_quit = true;
        m_thread->wait();
        wl_display_destroy_clients(m_display);
        wl_display_destroy(m_display);
    }

    State state;

private:
    wl_display *const m_display;
    Compositor m_compositor;
    Output m_output;
    XdgWmBase m_xdgWmBase;
    Importer m_importer;
    std::atomic<bool> m_quit = false;
    std::unique_ptr<QThread> m_thread;
};

class SetMainWindowTest : public QObject
{
    Q_OBJECT

public:
    explicit SetMainWindowTest(State *state)
        : m_state(state)
    {
    }

private Q_SLOTS:
    void initTestCase();
    void init();
    void cleanup();

    void testShowAgain();
    void testSetBeforeEachShow();
    void testSetWhileExposed();
    void testSameHandleWhileExposed();
    void testOtherHandle();
    void testEmptyHandle();

private:
    void show();
    void hide();
    QString parent();
    int importRequests();
    int importedCount();

    State *const m_state;
    std::unique_ptr<QWindow> m_window;
};

static void roundtrip()
{
    wl_display_roundtrip(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
}

void SetMainWindowTest::initTestCase()
{
#ifdef _LIBCPP_VERSION
    // libc++ compares the type of a std::any by address, and Qt and its users each have their own xdg_toplevel type info.
    QWindow window;
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    if (!window.nativeInterface<QNativeInterface::Private::QWaylandWindow>()->surfaceRole<::xdg_toplevel>()) {
        QSKIP("QWaylandWindow::surfaceRole() does not return the xdg_toplevel with libc++");
    }
#endif
}

void SetMainWindowTest::init()
{
    m_window = std::make_unique<QWindow>();
    m_window->resize(100, 100);
    QMutexLocker locker(&m_state->mutex);
    m_state->importRequests = 0;
}

void SetMainWindowTest::cleanup()
{
    m_window.reset();
    QCOMPARE(importedCount(), 0);
}

void SetMainWindowTest::show()
{
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
}

void SetMainWindowTest::hide()
{
    m_window->hide();
    QCOMPARE(parent(), QString());
}

QString SetMainWindowTest::parent()
{
    roundtrip();
    QMutexLocker locker(&m_state->mutex);
    return m_state->parent;
}

int SetMainWindowTest::importRequests()
{
    roundtrip();
    QMutexLocker locker(&m_state->mutex);
    return m_state->importRequests;
}

int SetMainWindowTest::importedCount()
{
    roundtrip();
    QMutexLocker locker(&m_state->mutex);
    return m_state->importedCount;
}

void SetMainWindowTest::testShowAgain()
{
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    for (int i = 0; i < 3; ++i) {
        show();
        QCOMPARE(parent(), QStringLiteral("a"));
        QCOMPARE(importedCount(), 1);
        hide();
    }
}

void SetMainWindowTest::testSetBeforeEachShow()
{
    for (int i = 1; i <= 3; ++i) {
        const QString handle = QString::number(i);
        KWindowSystem::setMainWindow(m_window.get(), handle);
        show();
        QCOMPARE(parent(), handle);
        QCOMPARE(importRequests(), i);
        QCOMPARE(importedCount(), 1);
        hide();
    }
}

void SetMainWindowTest::testSetWhileExposed()
{
    show();
    QCOMPARE(parent(), QString());

    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    QCOMPARE(parent(), QStringLiteral("a"));

    hide();
    show();
    QCOMPARE(parent(), QStringLiteral("a"));
}

void SetMainWindowTest::testSameHandleWhileExposed()
{
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    show();
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    QCOMPARE(parent(), QStringLiteral("a"));
    QCOMPARE(importRequests(), 1);
}

void SetMainWindowTest::testOtherHandle()
{
    // Only the last handle set before the window is shown applies.
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("b"));
    show();
    QCOMPARE(parent(), QStringLiteral("b"));
    QCOMPARE(importRequests(), 1);

    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("c"));
    QCOMPARE(parent(), QStringLiteral("c"));
    QCOMPARE(importedCount(), 1);

    hide();
    show();
    QCOMPARE(parent(), QStringLiteral("c"));
}

void SetMainWindowTest::testEmptyHandle()
{
    KWindowSystem::setMainWindow(m_window.get(), QStringLiteral("a"));
    show();
    QCOMPARE(parent(), QStringLiteral("a"));

    KWindowSystem::setMainWindow(m_window.get(), QString());
    QCOMPARE(parent(), QString());
    QCOMPARE(importedCount(), 0);

    hide();
    show();
    QCOMPARE(parent(), QString());
    QCOMPARE(importedCount(), 0);
}

int main(int argc, char *argv[])
{
    MockCompositor compositor;

    qputenv("QT_QPA_PLATFORM", "wayland");
    qputenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1");
    qunsetenv("QT_WAYLAND_SHELL_INTEGRATION");
    QGuiApplication app(argc, argv);
    // Prefer the plugin of the build directory to an installed one.
    QCoreApplication::setLibraryPaths(QStringList{QCoreApplication::applicationDirPath()} + QCoreApplication::libraryPaths());

    SetMainWindowTest test(&compositor.state);
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}

#include "kwindowsystem_wayland_setmainwindowtest.moc"
