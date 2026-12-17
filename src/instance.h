#pragma once

#include <QObject>

// Keeps Omasip to one copy per session, so the same SIP account is never
// registered twice: a second launch asks the running copy to show its window,
// then exits.
class Instance : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.higorhgon.omasip.Instance")

public:
    using QObject::QObject;

    // Takes the session-wide name, or, when another copy holds it, shows
    // that copy and returns false.
    bool claim();

public slots:
    Q_SCRIPTABLE void Show() { emit showRequested(); }

signals:
    void showRequested();
};
