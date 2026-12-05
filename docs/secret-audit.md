# Repository secret audit

**2026-12-04** · [OS-07 / GitHub issue #188](https://github.com/QuentinStoll/SpectraDsp/issues/188) · `Main` at `282414686b934717f97903920d62c6e4b61fdf76`

| Acceptance criterion | Result |
| --- | --- |
| Scan the current source | Gitleaks reported zero findings in the working tree, including modified tracked files and untracked files eligible for staging. |
| Scan the complete Git history | Gitleaks reported zero findings across the public mirror and the local clone. See coverage below. |
| Keep sensitive configuration outside the source | CI and the marketplace site already supply credentials through secrets or environment variables. `.gitignore` now excludes local `.env` files and preserves example files. |
| Revoke exposed credentials when necessary | The audit identified no credential that required revocation. |
| Document the audit results | This report records the scope, method, results and limits. |

## Coverage and method

- Scanned a snapshot of the existing files returned by `git ls-files --cached --others --exclude-standard` in Gitleaks directory mode. Git metadata, ignored local files and generated build output were outside the working-tree scan.
- Compared all 205 references advertised by GitHub against a fresh, non-shallow mirror. The mirror covered **595 commits** and **1,897 distinct file versions**, including branches, tags and available pull request head and merge refs. The separate local scan covered **491 commits** and **1,774 distinct file versions**, including local refs and reflogs.
- Used [Gitleaks 8.30.1](https://github.com/gitleaks/gitleaks/releases/tag/v8.30.1) with its default rules, `--redact=100`, `--max-decode-depth=2` and `--max-archive-depth=2`. Used `git --log-opts="--all --full-history -m --root --no-textconv --no-ext-diff"` for the mirror and added `--reflog` for the local clone. Scanned commit messages and the raw bytes of each distinct file version separately in directory mode to cover content beyond Git patches. A fabricated token confirmed that both scan modes detected a finding and redacted its value.

## Configuration reviewed

- Workflows pass GitHub Actions secrets to the relevant steps. The [Spectra DSP fetch script](../scripts/fetch_spectra_dsp.py) reads `SPECTRA_DSP_TOKEN` from the process environment. [CI workflow](../.github/workflows/CI.yml), [commit-check workflow](../.github/workflows/check-commits.yml)
- The marketplace server reads `GITHUB_RELEASES_TOKEN` from its environment. Its tracked example leaves the value empty. [Release lookup](../packaging/marketplace-site/lib/github-releases.ts), [environment example](../packaging/marketplace-site/env.local.example.fragment)
- `git check-ignore` verified five root and nested local `.env` paths are ignored and three example paths remain trackable. [Ignore rules](../.gitignore)

This audit covers repository content and history reachable from the references above. External release assets, deleted refs unavailable from GitHub, and credentials stored in deployment platforms were outside its scope. The GitHub secret-scanning alert endpoint required authenticated access, so those alerts were not reviewed. [GitHub endpoint requirements](https://docs.github.com/en/rest/secret-scanning/secret-scanning#list-secret-scanning-alerts-for-a-repository)
