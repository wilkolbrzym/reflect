# Security policy

## Supported versions

Reflect has no stable release yet. Pre-release canary builds are published from
`main` as `v0.1.0-canary.N` GitHub prereleases, and the current `main` branch is
supported. Only the latest canary prerelease and the current `main` branch
receive security fixes; earlier canary builds are superseded.

## Reporting a vulnerability

Do not open a public issue for a suspected vulnerability.

Use GitHub's private vulnerability reporting:

1. Open the repository's **Security** tab.
2. Choose **Report a vulnerability**.
3. Include the affected commit, compiler, platform, and a minimal reproduction.

If private reporting is unavailable, contact the maintainer directly on GitHub
to arrange a private channel before sharing details.

## Scope

Relevant reports include:

- Memory safety defects and undefined behavior in the engine or JSON modules.
- Parser denial of service through pathological input.
- Incorrect validation that accepts or rejects input unsafely.
- Build or CI supply-chain weaknesses.
- Accidental disclosure of credentials or private data.

Malformed input handling is covered by four Clang libFuzzer targets under
`tests/fuzz/`: DOM/clean, on-demand, stream/patch, and typed/builder/inheritance
surfaces. They are built with ASan+UBSan through `REFLECT_BUILD_FUZZERS=ON`,
run by the `Fuzz` workflow on manual dispatch and on pull requests labeled
`needs fuzzing`, and exercised with bounded seed smoke runs by the opt-in
ReflectSan workflow. Reports about malformed input handling are welcome.

## Automated security

- Dependabot alerts and security updates are enabled for GitHub Actions and the
  CI CMake requirement.
- CodeQL code scanning runs on `main` and on pull requests labeled `codeql`,
  covering actions, C/C++, and Python.
- Secret scanning and push protection are enabled; private vulnerability
  reporting is available through the repository's **Security** tab.

## Response

The maintainer will acknowledge a report, assess it, and coordinate a fix and
disclosure timeline. Please allow time for a fix before publishing details.
