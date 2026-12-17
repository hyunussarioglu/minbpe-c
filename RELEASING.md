# Releasing minbpe-c

## Prepare the release PR

1. Set `MINBPE_VERSION` in [minbpe/version.h](minbpe/version.h) and update
   [CHANGELOG.md](CHANGELOG.md). The tag adds a leading `v` to the version.
   The model format has its own version and changes independently.
2. Review [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), including
   redistribution terms for the bundled model data and attribution for the test text.
3. Check that both GCC and Clang pass on the PR and that the version is
   unused on the remote.

## Verify the merged commit

Use a clean Linux checkout of the reviewed commit on `main` with Git, GNU Make,
a C99 compiler, PCRE2 development files, `tar` and `sha256sum`. Confirm the
commit and release version before tagging.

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
also checks the digest, extracts the archive into a temporary directory,
builds and tests it without Git, stages an install and runs both the CLI and
a small C application against the installed files. The checks run offline.

## Tag and publish

For version 1.0.0, check that `git ls-remote --tags origin refs/tags/v1.0.0`
returns no matches. Only after verifying the merged commit, create and push
an annotated tag from the same checkout.

```sh
git tag -a v1.0.0 -m "minbpe-c 1.0.0"
git push origin refs/tags/v1.0.0
```

Draft a GitHub release for that tag using the changelog entry. Attach
`dist/minbpe-c-1.0.0.tar.gz` and `dist/minbpe-c-1.0.0.tar.gz.sha256` from the
verified build. Download both into one directory and run
`sha256sum -c minbpe-c-1.0.0.tar.gz.sha256` there before publishing. This
checksum covers the uploaded archive. GitHub also generates its own source
downloads.
