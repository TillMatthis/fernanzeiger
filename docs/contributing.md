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

From `frame-app/`, on JDK 21, with the Android SDK installed:

```bash
./gradlew lint testDebugUnitTest assembleDebug
```

Format Rust with `cargo fmt` before pushing. `rustfmt.toml` at the repository root is the config.

## CI

`.github/workflows/ci.yml` is the workflow for those checks. This repository is hosted on Origin. Origin does not run GitHub Actions by itself. Connect Depot or Buildkite on the codebase before expecting status checks. See the Origin apps documentation.
