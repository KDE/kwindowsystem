/*
    This file is part of the KDE libraries
    SPDX-FileCopyrightText: 2021 Aleix Pol <aleixpol@kde.org>
    SPDX-FileCopyrightText: 2023 Nicolas Fella <nicolas.fella@gmx.de>

    SPDX-License-Identifier: LGPL-2.1-or-later
*/

#ifndef KWAYLANDEXTRAS_H
#define KWAYLANDEXTRAS_H

#include <QFuture>
#include <QObject>
#include <QWindow>

#include <kwindowsystem_export.h>

/*!
 * \class KWaylandExtras
 * \inmodule KWindowSystem
 * \brief A collection of functions to do Wayland things.
 * \since 6.0
 */
class KWINDOWSYSTEM_EXPORT KWaylandExtras : public QObject
{
    Q_OBJECT

public:
    /*!
     *
     */
    static KWaylandExtras *self();

#if KWINDOWSYSTEM_ENABLE_DEPRECATED_SINCE(6, 19)
    /*!
     * Requests an xdg_activation_v1 token for a specific window \a win with the given \a app_id.
     *
     * \a serial Serial of the event that triggered the request.
     *
     * \sa lastInputSerial
     * \deprecated [6.19] Use xdgActivationToken() instead.
     */
    KWINDOWSYSTEM_DEPRECATED_VERSION(6, 19, "Use xdgActivationToken()")
    Q_INVOKABLE static void requestXdgActivationToken(QWindow *win, uint32_t serial, const QString &app_id);
#endif

    /*!
     * Offers the seat's current serial for the given \a window.
     */
    Q_INVOKABLE static quint32 lastInputSerial(QWindow *window);

#if KWINDOWSYSTEM_ENABLE_DEPRECATED_SINCE(6, 28)
    /*!
     * Requests to export the given \a window using xdg_foreign_v2.
     *
     * \sa windowExported
     * \since 6.0
     * \deprecated [6.28] Use exportToplevel() instead.
     */
    KWINDOWSYSTEM_DEPRECATED_VERSION(6, 28, "Use exportToplevel()")
    Q_INVOKABLE static void exportWindow(QWindow *window);

    /*!
     * Unexports the \a window previously exported using xdg_foreign_v2.
     *
     * Asks the compositor to revoke the handle.
     *
     * \since 6.0
     * \deprecated [6.28] Use unexportToplevel() instead.
     */
    KWINDOWSYSTEM_DEPRECATED_VERSION(6, 28, "Use unexportToplevel()")
    Q_INVOKABLE static void unexportWindow(QWindow *window);
#endif

    /*!
     * Requests to export the given \a window using xdg_foreign_v2.
     * The window must be a toplevel window and not a popup.
     *
     * If the export fails, an empty string will be the result of the operation.
     * \since 6.28
     */
    static QFuture<QString> exportToplevel(QWindow *window);

    /*!
     * Unexports the \a window previously exported exportToplevel()
     *
     * Asks the compositor to revoke a previously exported handle for \a window.
     *
     * \since 6.28
     */
    Q_INVOKABLE static void unexportToplevel(QWindow *window);

    /*!
     * Requests an xdg_activation_v1 token for a specific window \a window with the given \a appId.
     * The \a serial indicates an event that triggered the request.
     *
     * The appId may be empty, in which case any application can use the token. This should usually be avoided!
     *
     * \note No xdgActivationTokenArrived() signal will be emitted for this token. Use the QFuture instead.
     *
     * \since 6.19
     */
    static QFuture<QString> xdgActivationToken(QWindow *window, uint32_t serial, const QString &appId);

    /*!
     * Requests an xdg_activation_v1 token for a specific window \a window with the given \a appId.
     * The last received input serial will be used to request the token.
     *
     * The appId may be empty, in which case any application can use the token. This should usually be avoided!
     *
     * \note No xdgActivationTokenArrived() signal will be emitted for this token. Use the QFuture instead.
     *
     * \since 6.19
     */
    static QFuture<QString> xdgActivationToken(QWindow *window, const QString &appId);

    /*!
     * Assigns the specified \a tag to the given \a window.
     *
     * \since 6.22
     */
    static void setXdgToplevelTag(QWindow *window, const QString &tag);

    /*!
     * Assigns the specified \a description to the given \a window.
     *
     * \since 6.22
     */
    static void setXdgToplevelDescription(QWindow *window, const QString &description);

    /**
     * Why a session is being asked for, which tells the compositor how much of the window
     * management state to restore. Mirrors xdg_session_manager_v1.reason.
     * @since 6.30
     */
    enum class SessionReason {
        Launch = 1, /**< started from a launcher: geometry, but placed on the current workspace */
        Recover = 2, /**< started again after a crash: workspace and stacking order as well */
        SessionRestore = 3, /**< restored with the session: everything the compositor kept */
    };
    Q_ENUM(SessionReason)

    /**
     * Ask the compositor for the session named @p sessionId, or for a new one when it is empty.
     * Call this before creating any window. sessionIdChanged() carries the id to store for the
     * next run. Does nothing where the compositor has no session management.
     * @since 6.30
     */
    static void startSession(SessionReason reason, const QString &sessionId = QString());

    /**
     * The id of the session in use, empty until the compositor has named it.
     * @since 6.30
     */
    static QString sessionId();

    /**
     * Put @p window in the session under @p name, a name the application keeps across runs.
     * @since 6.30
     */
    static void addWindowToSession(QWindow *window, const QString &name);

    /**
     * Ask for the state the session holds for @p name and put @p window in the session under it.
     * The window must not have been shown yet: the compositor only applies state to a toplevel
     * that asks before its first commit. windowRestoredFromSession() says it had some.
     * @since 6.30
     */
    static void restoreWindowFromSession(QWindow *window, const QString &name);

    /**
     * Forget what the session holds for @p name, for a window the user closed on purpose.
     * @since 6.30
     */
    static void removeWindowFromSession(const QString &name);

Q_SIGNALS:
#if KWINDOWSYSTEM_ENABLE_DEPRECATED_SINCE(6, 19)
    /*!
     * Activation \a token to pass to the client.
     *
     * \a serial Serial of the event that triggered the request
     *
     * \sa requestXdgActivationToken
     * \deprecated [6.19] Use xdgActivationToken() instead.
     */
    KWINDOWSYSTEM_DEPRECATED_VERSION(6, 19, "Use xdgActivationToken()") void xdgActivationTokenArrived(int serial, const QString &token);
#endif

#if KWINDOWSYSTEM_ENABLE_DEPRECATED_SINCE(6, 28)
    /*!
     * The \a handle of the given \a window to pass to the client.
     * \sa exportWindow
     * \since 6.0
     * \deprecated [6.28] Use exportToplevel() instead.
     */
    void windowExported(QWindow *window, const QString &handle);

    /**
     * The compositor named the session, or dropped it because another client took the id, in
     * which case @p sessionId is empty and what was stored should be discarded.
     * @since 6.30
     */
    void sessionIdChanged(const QString &sessionId);

    /**
     * The compositor had state for @p name and has applied it to @p window.
     * @since 6.30
     */
    void windowRestoredFromSession(QWindow *window, const QString &name);

#endif

private:
    KWaylandExtras();
    ~KWaylandExtras();

    void *d;
};

#endif
