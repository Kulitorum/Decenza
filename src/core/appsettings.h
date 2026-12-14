#pragma once

#include <QSettings>

// The one handle onto Decenza's settings store. Nothing else constructs a QSettings,
// in either the explicit organization/application form or the default form, because:
//
//   * There is exactly one store. Any other construction can resolve through
//     QCoreApplication's org/app identity to a different store.
//
//   * Tests cannot touch a developer's real preferences. The DECENZA_TESTING
//     branch below redirects to a PID-scoped temp file.
//
// A subclass rather than an `appSettings()` factory: QSettings is a non-copyable
// QObject, so a factory cannot return one by value, and a reference to a shared
// instance would race the background-thread reads in ShotHistoryStorage and
// CoffeeBagStorage.
class AppSettings : public QSettings
{
public:
    AppSettings();
};
