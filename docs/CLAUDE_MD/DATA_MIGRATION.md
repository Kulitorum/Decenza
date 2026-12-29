## Data Migration (Device-to-Device Transfer)

Transfer profiles, shots, settings, media, and AI conversations between devices over WiFi.

### Key Files
- [DataMigrationClient](../../src/core/datamigrationclient.cpp) - Client-side discovery, authentication, and import
- [Backup handlers](../../src/network/shotserver_backup.cpp) serve the transfer endpoints.
- `src/network/shotserver.cpp` - Route dispatch (routes `/api/backup/*` to handlers)
- `qml/pages/settings/SettingsHistoryDataTab.qml` opens `DeviceMigrationDialog`

### How It Works
1. **Source device**: Enable Network under Settings → Connections
2. **Target device**: Choose Settings → History & Data → Import from Another Device
3. Client broadcasts UDP discovery packet (`DECENZA_DISCOVER`) to port 8889
4. Servers respond with device info (name, URL, platform)
5. Client filters out own device (compares sender IP against local network interfaces), shows discovered servers
6. If discovery fails, user can enter IP:port manually (e.g., `192.168.1.100:8888`)
7. If the server requires authentication, user is prompted for a TOTP code
8. User selects device and imports desired data types

A source below the [upgrade floor](../SHOT_HISTORY.md#upgrades-and-worker-connections) is refused before anything imports. The manifest reports `shotSchemaVersion`; for a source too old to report it, its database is downloaded and checked before any category is applied (the shots step doubles as the check when it is queued), and a database that cannot be fetched or read refuses the transfer. Backup files are checked by the archive's `shots.db` schema version. The message tells the user to go through Decenza 2.1.0 first.

### REST Endpoints (on ShotServer)
- `GET /api/backup/manifest` - List available data (counts, sizes; incl. `recipeCount`/`bagCount`/`equipmentCount`)
- `GET /api/backup/settings` - Export settings JSON
- `GET /api/backup/extra-settings` - Export extra QSettings and the selected language's custom strings — LAN parity with the full archive's `extra_settings.json`
- `GET /api/backup/profiles` - List profile filenames
- `GET /api/backup/profile/{category}/{filename}` - Download single profile
- `GET /api/backup/shots` - Download a SQLite backup of `shots.db`
- `GET /api/backup/media` - List media files
- `GET /api/backup/media/{filename}` - Download media file
- `GET /api/backup/ai-conversations` - Export AI conversations
- `GET /api/backup/full` - Download full backup archive

### Import Options

Backup restore accepts `.zip` and `.dcbackup` archives. Legacy standalone `.db` backups are not listed or accepted by backup restore/upload.

- **Import All**: Settings, profiles, shots, media, AI conversations (merged with existing data)
- **Replace All**: Downloads a full backup and runs the existing replace restore. A confirmation warns that current data will be replaced; cancellation is unavailable once restore begins.
- **Individual**: Import only specific data types (Settings, Profiles, Shots, Media, AI Conversations buttons)

### Coverage parity (finish-recipes-first-class)
Coverage on both paths (LAN device-to-device and `.dcbackup` full archive):
- **SAW learning** (`saw/*` keys) rides `SettingsSerializer` (`sawLearningExport`/`sawLearningImport`), so it lands in the LAN settings **and** the archive `settings.json`. Portable across devices — deliberately NOT excluded like the machine-specific flow calibration.
- **Extra settings** (shot-map location, accessibility, language): the LAN client now fetches `/api/backup/extra-settings` (chained after the settings import), matching what the archive already bundled.
- **Customized translations** for the selected language travel with settings. Older backups and source devices do not contain them; other languages can be transferred with the Language page's file export and import.
- **Flow calibration** and **mqttPassword** remain intentionally excluded on import (machine/broker specific).

### What rides inside "Shots"

`DataMigrationClient` includes this step whenever the manifest reports shots, recipes, bags or equipment. A source with no shots can still transfer the other records.

The Shots import ships the whole `shots.db` file, so several tables travel and are row-remapped during the merge (`ShotHistoryStorage::importDatabaseStatic`), in order: **equipment** (`importEquipmentStatic`) → **coffee bags** and their **`bean_values`** rows (`importBagsStatic`; a merge folds a source bag into a destination bag of the same kind, bean and roast date, its differing values becoming rows of that bag) → **recipes** (`importRecipesStatic`, remaps `equipment_id`; a legacy source's absolute `temp_override_c` is staged and converted to a relative `temp_offset_c`) → **shots** (remaps `equipment_id`, `bean_values_id`, `recipe_id`, and carries `steam_json`/`hot_water_json`; a source from before schema 56 links each shot's bean columns by migration 56's rule). These are not separate UI buttons — they fold into "Shots" and transfer even when the source has no shots.

Added-water outcomes travel in the shot-only `hot_water_result_json` column (migration 47), independently of the vessel specification. Current-source imports preserve the result, measurement source and configured temperature; sources lacking the column import NULL (unrecorded), never a result inferred from the vessel target. Merge/replace imports and metadata edits retain the same distinction.
