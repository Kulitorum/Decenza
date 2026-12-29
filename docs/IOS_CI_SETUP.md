# iOS CI/CD Setup for GitHub Actions

For test builds, publication conditions and artifact retention see [CI/CD](CLAUDE_MD/CI_CD.md). This guide covers signing and credentials.

## Required GitHub Secrets

Go to your repo → **Settings** → **Secrets and variables** → **Actions** → **New repository secret**

| Secret Name | Description |
|-------------|-------------|
| `P12_CERTIFICATE_BASE64` | Your distribution certificate (base64 encoded) |
| `P12_PASSWORD` | Password for the .p12 file |
| `PROVISIONING_PROFILE_BASE64` | Your App Store provisioning profile (base64 encoded) |
| `PROVISIONING_PROFILE_NAME` | Name of the provisioning profile (as shown in Apple Developer Portal) |
| `WIDGET_PROVISIONING_PROFILE_BASE64` | Widget distribution profile (base64 encoded) |
| `WIDGET_PROVISIONING_PROFILE_NAME` | Widget provisioning profile name |
| `KEYCHAIN_PASSWORD` | Random password for the temporary build keychain |
| `APPLE_TEAM_ID` | Your Apple Developer Team ID (10 characters) |
| `APP_STORE_CONNECT_API_KEY_ID` | App Store Connect API Key ID |
| `APP_STORE_CONNECT_API_ISSUER_ID` | App Store Connect API Issuer ID |
| `APP_STORE_CONNECT_API_KEY_BASE64` | App Store Connect API private key (base64 encoded) |

## Step-by-Step Setup

### 1. Export Distribution Certificate (.p12)

On your Mac:

1. Open **Keychain Access**
2. Select **login** keychain → **My Certificates** category
3. Find the distribution identity used by both profiles. The packaging project requests `iPhone Distribution`.
4. Right-click → **Export**
5. Save as `.p12` file with a password
6. Convert to base64:
   ```bash
   base64 -i certificate.p12 | pbcopy
   ```
7. Paste into GitHub secret: `P12_CERTIFICATE_BASE64`
8. Add the password to: `P12_PASSWORD`

### 2. Download Provisioning Profile

1. Go to [Apple Developer Portal](https://developer.apple.com/account/resources/profiles/list)
2. Find your **App Store** distribution profile for `io.github.kulitorum.decenza`
3. Download the `.mobileprovision` file
4. Note the profile name (e.g., "Decenza App Store") → add to `PROVISIONING_PROFILE_NAME`
5. Convert to base64:
   ```bash
   base64 -i profile.mobileprovision | pbcopy
   ```
6. Paste into GitHub secret: `PROVISIONING_PROFILE_BASE64`

Repeat for `io.github.kulitorum.decenza.widget` using the widget profile secrets. Both profiles must include the certificate exported above and match their respective entitlements.

### 3. Find Your Team ID

1. Go to [Apple Developer Membership](https://developer.apple.com/account/#!/membership)
2. Copy your **Team ID** (10-character alphanumeric)
3. Add to GitHub secret: `APPLE_TEAM_ID`

### 4. Create App Store Connect API Key

This is used for uploading to App Store Connect without your Apple ID password.

1. Go to [App Store Connect → Users and Access → Keys](https://appstoreconnect.apple.com/access/api)
2. Click **+** to create a new key
3. Name: `GitHub Actions` (or whatever you like)
4. Access: **App Manager** (minimum needed for uploads)
5. Click **Generate**
6. **Download the .p8 file immediately** (you can only download once!)
7. Note the **Key ID** (shown in the table) → add to `APP_STORE_CONNECT_API_KEY_ID`
8. Note the **Issuer ID** (shown at top of page) → add to `APP_STORE_CONNECT_API_ISSUER_ID`
9. Convert the .p8 to base64:
   ```bash
   base64 -i AuthKey_XXXXXXXXXX.p8 | pbcopy
   ```
10. Paste into GitHub secret: `APP_STORE_CONNECT_API_KEY_BASE64`

### 5. Set a Keychain Password

Generate a random password for `KEYCHAIN_PASSWORD`. Keep credentials, exported keys and encoded copies private.

## Renewal

When the certificate changes, export the new identity with its private key, regenerate both provisioning profiles against it and update their secrets together. For an expiring profile, renew it with the existing valid signing identity and update its encoded contents and name. Check which certificate the profile includes with `security cms -D -i profile.mobileprovision` under `DeveloperCertificates`.

## Troubleshooting

### "No signing certificate found"
- Make sure the certificate hasn't expired
- Verify the base64 encoding is correct (no newlines)

### "Provisioning profile doesn't match"
- Ensure the profile is for App Store distribution (not Development or Ad Hoc)
- Check the bundle ID matches: `io.github.kulitorum.decenza`

### "API key not authorized"
- Ensure the API key has at least "App Manager" role
- Verify the Issuer ID is correct (easy to confuse with Team ID)

### Build succeeds but upload fails
- Check whether the IPA reached the release assets. The workflow attempts the App Store Connect upload before the Actions artifact step, so the artifact may be missing. A signed IPA can also be uploaded via Transporter.
