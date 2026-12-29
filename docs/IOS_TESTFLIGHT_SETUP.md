# iOS TestFlight Setup

See [CI/CD](CLAUDE_MD/CI_CD.md#publishing-releases) for when builds upload to App Store Connect. Once uploaded, builds appear in TestFlight for distribution to testers. App Store submission remains a separate manual step.

## One-Time Setup in App Store Connect

### 1. Create a Test Group

1. Go to [App Store Connect](https://appstoreconnect.apple.com/) → My Apps → Decenza → TestFlight
2. Click **+** next to "Internal Testing" or "External Testing"
   - **Internal**: Up to 100 Apple Developer team members, no review needed
   - **External**: Up to 10,000 testers, first build requires Apple review
3. Name the group (e.g., "Beta Testers")

### 2. Enable Public Link

In the external test group, enable **"Enable Public Link"**. This generates a shareable URL (e.g., `https://testflight.apple.com/join/XXXXXXXX`) that anyone can use to join the beta — no email invite needed.

Share this link privately (Discord, forum, direct message) with testers you want to include. You can set a tester limit and disable the link at any time.

Alternatively, you can add testers individually by email if you prefer a controlled list.

### 3. Enable Automatic Distribution (Optional)

In the test group settings, enable **"Automatically distribute new builds"**. This distributes eligible builds after processing and any required beta review.

Without this, each new build must be manually enabled for distribution in the TestFlight tab.

## How CI Builds Flow to TestFlight

1. App Store Connect processes an uploaded build.
2. Once eligible for distribution, the build is available to the selected groups according to their distribution settings.

## Submitting a Stable Build to the App Store

Uploading to App Store Connect does **not** publish to the App Store. To release publicly:

1. Go to App Store Connect → My Apps → Decenza
2. Click **+** next to the version number (or create a new version)
3. In the Build section, select the build you want to release
4. Fill in release notes and any required metadata
5. Submit for App Review
6. Once approved, choose manual release or automatic release

## Troubleshooting

### Build not appearing in TestFlight
- Processing can take 5–15 minutes after upload
- Check the "Activity" tab in App Store Connect for processing status
- Ensure the build's version/build number is newer than existing builds

### Testers not receiving notifications
- Verify testers accepted the TestFlight invite
- Check that automatic distribution is enabled for the test group
- Testers must have the TestFlight app installed

### Upload fails in CI
- Verify App Store Connect API credentials are not expired (`APP_STORE_CONNECT_API_KEY_*` secrets)
- Check that the provisioning profile and certificate are still valid
- See [iOS signing setup](IOS_CI_SETUP.md#renewal) for credential renewal steps
