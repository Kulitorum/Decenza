# Platform builds

Follow [Building](../../CLAUDE.md#building) for local agent work.
Use the [project Qt version](../../qt-version.txt), the kit matching the target
and [the web client setup](../../tools/webclient/README.md) for a paired build.
[Release automation](../../.github/workflows/release.yml) contains the platform
commands and packaging inputs used in CI.

## Local configuration

- Use a separate build directory per kit and generator. For multi-config
  generators check the selected configuration and [test options](TESTING.md#building-and-running).
- On Windows and Linux, check the packaged Qt OpenSSL plugin and matching
  runtime on a clean machine. [macOS selects Secure Transport](../../src/main.cpp).
- For local versus prebuilt web bundles and long rebuilds see
  [build performance](BUILD_PERFORMANCE.md). A host must ship with its matching
  browser package.

## Apple

For iOS, use the device kit with matching macOS host tools. CI compiles the
app with Ninja. [The widget injection script](../../ios/inject_widget_extension.rb)
can add the extension to a generated Xcode project or create the packaging
project for a prebuilt app. The latter takes the Ninja-built app as its third
argument. Rerun the script after regenerating the Xcode project. Sign both
targets and provision the same App Group for both IDs. A custom `IOS_BUNDLE_ID`
does not change the script’s widget ID. Check the embedded extension and
[shared keys](WIDGET_SNAPSHOT.md#changing-the-snapshot) in the archive.

See [iOS signing](../IOS_CI_SETUP.md), [TestFlight](../IOS_TESTFLIGHT_SETUP.md)
and [crash symbolication](IOS_CRASH_SYMBOLICATION.md). For macOS check signing,
entitlements and the packaged runtime when behavior differs after installation.

## Windows

Use a matching MSVC kit and architecture. For Inno Setup copy
[the template](../../installer/TEMPLATE_setupvars.iss) to local
`installer/setupvars.iss`. Check paths against [setup.iss](../../installer/setup.iss).
The installer checks for both OpenSSL runtime DLLs.

## Android

The release job builds a signed APK using Qt’s Android deployment tooling.
Check the package ID, signing identity and version code when an upgrade is
refused. Keep keystores and credentials out of the repository.
See [release checks](CI_CD.md#publishing-releases). On tablets without Google
Play Services check actual location providers, permissions and GPS reception
before diagnosing Shot Map.
