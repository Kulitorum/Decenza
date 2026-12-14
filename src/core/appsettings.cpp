#include "appsettings.h"

#ifdef DECENZA_TESTING

#include "settings.h"   // Settings::testQSettingsPath()

AppSettings::AppSettings()
    : QSettings(Settings::testQSettingsPath(), QSettings::IniFormat)
{
}

#else

namespace {

// The canonical store identity. Named here and nowhere else.
//
// Explicit rather than the default constructor: the default form resolves against
// QCoreApplication state that main.cpp temporarily reassigns while migrating the old
// "Decenza DE1" application name, so a handle constructed then would address a
// different store. tst_appsettings asserts the two forms otherwise agree.
constexpr auto kOrganization = "DecentEspresso";
constexpr auto kApplication = "Decenza";

}   // namespace

AppSettings::AppSettings()
    : QSettings(QString::fromLatin1(kOrganization), QString::fromLatin1(kApplication))
{
}

#endif
