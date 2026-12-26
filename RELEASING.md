# Releasing minbpe-c

## Prepare the release PR

1. Set `MINBPE_VERSION` in [minbpe/version.h](minbpe/version.h). The build
   uses it for the CLI, installed headers and archive name. The Git tag adds
   a leading `v`. Keep the serialized model version independent.
2. Move the unreleased changes into a versioned [changelog entry](CHANGELOG.md).
   Update the [installation instructions](README.md#building-and-installing),
   CLI examples, upgrade notes and version references in this checklist.
3. Review [third-party notices](THIRD_PARTY_NOTICES.md), including the
   bundled model data and attribution for the test text.
4. Run `make distcheck` from a clean commit. Check that the GCC, Clang and
   tiktoken jobs pass on the PR. Verify the tag is unused on the remote.

## Verify the merged commit

Use a fresh Linux checkout of the reviewed commit on `main` with Git, GNU Make,
a C99 compiler, PCRE2 10.30 or newer, `tar` and `sha256sum`. Confirm that
`git status` is clean, the commit is the intended merge and the CLI reports
`minbpe 1.2.0`. Build the release assets from this commit. The PR archive
was built from a different commit.

```sh
git status --short
git log -1 --oneline
make all test
./bin/minbpe --version
make sanitize
make distcheck
```

`make dist` builds a source archive from `HEAD` and writes its SHA-256 checksum.
It requires a clean tracked tree and skips untracked files. `make distcheck`
also verifies the checksum, builds and tests the extracted source without
Git and stages an install. It checks the installed release notes, license,
notices and model files, runs the CLI in single-input and line modes and
links a C application against the installed headers and library.

These checks run offline. To repeat the separate reference check on the
merged commit, follow the [tiktoken instructions](README.md#check-compatibility-with-tiktoken).
The first run may download all three reference encodings. The test rebuilds
all six model files and checks each encoding’s vocabulary and batch results.

## Tag and publish

Before tagging, run `git ls-remote --tags origin refs/tags/v1.2.0`.
It must succeed with no matching ref. Create and push the annotated tag
from the same verified checkout.

```sh
git tag -a v1.2.0 -m "minbpe-c 1.2.0"
git push origin refs/tags/v1.2.0
```

Draft the GitHub release for `v1.2.0` from the [changelog](CHANGELOG.md#120).
Include the new `o200k_base` and `r50k_base` options, the unchanged
`cl100k_base` default and the upgrade notes for C applications.

Attach `dist/minbpe-c-1.2.0.tar.gz` and
`dist/minbpe-c-1.2.0.tar.gz.sha256` from the merged commit. Download both
assets into one directory and run `sha256sum -c minbpe-c-1.2.0.tar.gz.sha256`
there before publishing. This checksum covers the uploaded archive.
GitHub also generates its own source downloads.
