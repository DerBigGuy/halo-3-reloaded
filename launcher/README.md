# Halo Reloaded moved

The [Halo Reloaded launcher](https://github.com/madebyjordan/halo-reloaded-launcher) has its own source, menu, installer and release checks for Windows, Linux and macOS. See [launcher releases](https://github.com/madebyjordan/halo-reloaded-launcher/releases) and [build instructions](https://github.com/madebyjordan/halo-reloaded-launcher#build-and-check).

Launchers through 1.3.1 check the game repository for updates. After publishing the first signed 1.4.0 packages in the launcher repository, run **Actions → Legacy launcher upgrade** here with **Publish** off. It compares the published packages, both sidecars for each platform and GitHub’s asset digests with the pinned verifier.

After a successful check, run it once with **Publish** enabled. It creates the `halo-reloaded` prerelease here and verifies it before and after making it public. Leave those files available for returning players. Upgraded clients and new standalone game builds use the launcher repository directly. Future launcher releases run there.
