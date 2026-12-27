import Decenza

// A graph option that is one on/off value of the "graph" preferences.
GraphOptionToggleCard {
    id: preferenceCard

    required property PreferenceWrite writer
    required property string preference

    enabled: preferenceCard.writer.ready
    checked: preferenceCard.writer.displayedValue(preferenceCard.preference,
        SettingsPreferencesService.preferences["graph." + preferenceCard.preference] === true)
    onToggled: (enabled) => preferenceCard.writer.submit(preferenceCard.preference, enabled)
}
