# Contributing

Development is trunk-based on `main`. There is no long-lived integration branch.

- Branch from `main` for one change. Keep the branch short-lived.
- Open a small pull request. One concern per PR.
- Commit messages follow [Conventional Commits](https://www.conventionalcommits.org/): `feat:`, `fix:`, `docs:`, `chore:`, `refactor:`, `test:`.
- User-visible changes go under `## [Unreleased]` in `CHANGELOG.md` in the same pull request.

## Checks

From `hub/`:

```bash
cargo fmt --check
cargo clippy --workspace --locked -- -D warnings
cargo test --workspace --locked
```

From `clients/android/`, on JDK 21, with the Android SDK installed:

```bash
./gradlew lint testDebugUnitTest assembleDebug
```

Format Rust with `cargo fmt` before pushing. `rustfmt.toml` at the repository root is the config.

## CI

`.github/workflows/ci.yml` runs those checks with GitHub Actions on every push to `main` and on every pull request. The frame job also uploads the debug APK as the `frame-debug-apk` artifact.
