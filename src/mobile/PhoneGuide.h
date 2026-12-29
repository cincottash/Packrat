// The Guide screens: the articles of core/Guide.h written for the phone, which of their steps are done (what the app
// sees by itself, and what the user ticked), and the search.
#pragma once

#include "PhoneDocker.h"
#include "PhoneNetwork.h"
#include "PhoneTailscale.h"

#include "core/Guide.h"

#include <QHash>
#include <QVariantList>

class PhoneGuide : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.guide")
    Q_PROPERTY(QVariantList start READ start NOTIFY changed)          // the large cards: id, title, foot
    Q_PROPERTY(QVariantList topics READ topics CONSTANT)              // name, icon, info, articles (id, title, info)
    Q_PROPERTY(QVariantList problems READ problems CONSTANT)          // article, part, text
    Q_PROPERTY(int round READ round NOTIFY changed)                   // counts up when another step is done
public:
    PhoneGuide(PhoneStore& store, PhoneServer& server, PhoneNetwork& network, PhoneTailscale& tailscale, PhoneDocker& docker, QObject* parent = nullptr);

    QVariantList start() const;
    QVariantList topics() const;
    QVariantList problems() const;
    int round() const { return m_round; }

    Q_INVOKABLE void look();                                          // a screen of the guide is open: how far is everything?
    // id, title, name, intro, steps (how many) and items: what's under each other on the screen, each with its kind.
    Q_INVOKABLE QVariantMap article(const QString& id) const;
    Q_INVOKABLE QVariantList steps(const QString& id) const;          // state (done, now, later), text (how it's known), seen (by the app)
    Q_INVOKABLE QString foot(const QString& id) const;                // "5 minutes, 2 of 5 done"
    Q_INVOKABLE void tick(const QString& id, int step, bool on);
    Q_INVOKABLE QVariantList find(const QString& words) const;        // article, part, title, text
    Q_INVOKABLE QString html(const QString& text, const QString& linkColor, const QString& codeColor) const;
    Q_INVOKABLE void copy(const QString& text);

signals:
    void changed();
    void said(const QString& text);

private:
    QString seen(const QString& name) const;                          // one of the guide's `done` names; empty: not done, or not known
    bool isTicked(const core::guide::Article& a, const core::guide::Part& p) const;
    int doneCount(const core::guide::Article& a) const;
    void again();

    PhoneStore& m_store;
    PhoneServer& m_server;
    PhoneNetwork& m_network;
    PhoneTailscale& m_tailscale;
    PhoneDocker& m_docker;
    const core::guide::Guide& m_guide;
    QHash<QString, QString> m_known;
    int m_round = 0;
};
