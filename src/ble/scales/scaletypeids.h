#pragma once

#include <QString>

// Dependency-free (no QtBluetooth, no scale drivers) so Settings and unit tests can
// key on scale type-ids without linking ScaleFactory and every driver.
enum class ScaleType {
    Unknown,
    // The Half Decent Scale is ONE physical scale reachable over three transports;
    // each is a distinct type-id so per-transport state (e.g. SAW latency) stays isolated.
    DecentScale,      // Bluetooth
    DecentScaleWifi,
    DecentScaleUsb,
    Acaia,
    AcaiaPyxis,
    Felicita,
    Skale,
    HiroiaJimmy,
    Bookoo,
    SmartChef,
    Difluid,
    EurekaPrecisa,
    SoloBarista,
    AtomheartEclair,
    VariaAku,
    Integrated,       // Built into the machine
    // ADDING A TYPE? Three places, and only the first two are compiler-checked:
    //   1. scaleTypeId() / scaleTypeName() switches — enforced by -Wswitch (no default:).
    //   2. kAll in scaletypeids.cpp — NOT enforced by anything. Miss it and
    //      isCanonicalScaleTypeId() rejects the new scale, so SAW silently keys its
    //      shots on the saved primary and corrupts another scale's learned pool.
    //   3. If you add AFTER Timemore, move the loop bound in
    //      tst_saw_settings::everyScaleTypeIsInTheCanonicalVocabulary, which is what
    //      catches (2). It iterates Unknown+1 .. Timemore and cannot see past the end.
    Timemore  // keep last, or update the test bound above
};

// The type-id is the stable key for everything persisted per scale (`scale/type`,
// known scales, SAW learning) and matches ScaleDevice::type(). The display name is
// a label only: renaming it must never change a key. See docs/CLAUDE_MD/SAW_LEARNING.md.
namespace ScaleTypeIds {

// Empty for ScaleType::Unknown.
QString scaleTypeId(ScaleType type);

QString scaleTypeName(ScaleType type);

// Accepts a legacy display name or an id. Unrecognized strings are returned
// unchanged so no data is ever destroyed.
QString normalizeScaleTypeId(const QString& typeOrName);

// True only for a canonical id of a physical scale. A legacy display name is NOT
// accepted ("Decent Scale" -> false); normalize first if the caller might hold one.
// False for the virtual scales (FlowScale's "flow", the base type()'s ""), which is
// how SAW learning decides whether to key on the serving scale at all.
bool isCanonicalScaleTypeId(const QString& typeId);

// Empty for anything isCanonicalScaleTypeId() rejects, so a virtual scale never
// renders as "Unknown".
QString scaleTypeNameForId(const QString& typeId);

}  // namespace ScaleTypeIds
