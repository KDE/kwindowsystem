/*
    SPDX-FileCopyrightText: 2026 Méven Car <meven@kde.org>

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

#include "helpers.h"
#include "waylandxdgsessionv1_p.h"

WaylandXdgSessionManagerV1::WaylandXdgSessionManagerV1()
    : QWaylandClientExtensionTemplate<WaylandXdgSessionManagerV1>(1)
{
    initialize();
}

WaylandXdgSessionManagerV1::~WaylandXdgSessionManagerV1()
{
    if (isQpaAlive() && isActive()) {
        destroy();
    }
}

WaylandXdgSessionManagerV1 *WaylandXdgSessionManagerV1::self()
{
    static WaylandXdgSessionManagerV1 *instance = new WaylandXdgSessionManagerV1;
    return instance;
}

WaylandXdgSessionV1::WaylandXdgSessionV1(::xdg_session_v1 *object, const QString &requestedId, QObject *parent)
    : QObject(parent)
    , QtWayland::xdg_session_v1(object)
    , m_sessionId(requestedId) // kept as it is where the compositor restores this session
{
}

WaylandXdgSessionV1::~WaylandXdgSessionV1()
{
    // destroy() leaves the session on the compositor for the next run; remove() is what forgets it.
    if (isInitialized()) {
        destroy();
    }
}

QString WaylandXdgSessionV1::sessionId() const
{
    return m_sessionId;
}

void WaylandXdgSessionV1::xdg_session_v1_created(const QString &id)
{
    m_sessionId = id;
    Q_EMIT sessionIdChanged(id);
}

void WaylandXdgSessionV1::xdg_session_v1_restored()
{
    Q_EMIT restored();
}

void WaylandXdgSessionV1::xdg_session_v1_replaced()
{
    // Another client took the id, so this session holds nothing and the id must not be stored.
    m_sessionId.clear();
    Q_EMIT sessionIdChanged(QString());
}

WaylandXdgToplevelSessionV1::WaylandXdgToplevelSessionV1(::xdg_toplevel_session_v1 *object, QObject *parent)
    : QObject(parent)
    , QtWayland::xdg_toplevel_session_v1(object)
{
}

WaylandXdgToplevelSessionV1::~WaylandXdgToplevelSessionV1()
{
    if (isInitialized()) {
        destroy();
    }
}

void WaylandXdgToplevelSessionV1::xdg_toplevel_session_v1_restored()
{
    Q_EMIT restored();
}

#include "moc_waylandxdgsessionv1_p.cpp"
