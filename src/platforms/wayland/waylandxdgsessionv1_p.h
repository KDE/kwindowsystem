/*
    SPDX-FileCopyrightText: 2026 Méven Car <meven@kde.org>

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#pragma once

#include "qwayland-xdg-session-management-v1.h"

#include <QObject>
#include <QtWaylandClient/QWaylandClientExtension>

class WaylandXdgSessionManagerV1 : public QWaylandClientExtensionTemplate<WaylandXdgSessionManagerV1>, public QtWayland::xdg_session_manager_v1
{
    Q_OBJECT

public:
    ~WaylandXdgSessionManagerV1() override;

    static WaylandXdgSessionManagerV1 *self();

private:
    WaylandXdgSessionManagerV1();
};

// The session the compositor keeps window management state in. Its id is the handle to ask for the
// same state next time, and the compositor is the one that names it: an id this client made up is
// not one the compositor knows.
class WaylandXdgSessionV1 : public QObject, public QtWayland::xdg_session_v1
{
    Q_OBJECT

public:
    WaylandXdgSessionV1(::xdg_session_v1 *object, const QString &requestedId, QObject *parent = nullptr);
    ~WaylandXdgSessionV1() override;

    QString sessionId() const;

Q_SIGNALS:
    void sessionIdChanged(const QString &sessionId);
    void restored();

protected:
    void xdg_session_v1_created(const QString &id) override;
    void xdg_session_v1_restored() override;
    void xdg_session_v1_replaced() override;

private:
    QString m_sessionId;
};

// One window inside that session. The compositor answers "restored" when it had state under this
// name and has applied it.
class WaylandXdgToplevelSessionV1 : public QObject, public QtWayland::xdg_toplevel_session_v1
{
    Q_OBJECT

public:
    WaylandXdgToplevelSessionV1(::xdg_toplevel_session_v1 *object, QObject *parent = nullptr);
    ~WaylandXdgToplevelSessionV1() override;

Q_SIGNALS:
    void restored();

protected:
    void xdg_toplevel_session_v1_restored() override;
};
