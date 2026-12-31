# Contributing to Wireless Dock

Read the [architecture](ARCHITECTURE.md) and the [Mac](BUILD_MACOS.md) or
[Windows](BUILD_WINDOWS.md) build guide. Start from the same revision on
both machines. Keep each change focused on one user-visible behavior.

- For a bug fix, capture the failing case and add a focused regression check.
- Keep settings and protocol changes compatible with older peers, or document why a paired update is required.
- Record the builds, displays and operating systems actually tested. Distinguish simulated checks from real input and hardware results.
- Use the offscreen [screenshot fixture](windows-client/ui/README.md#test) when updating documentation.
- Keep private profiles, local paths and machine logs out of changes. Follow the [reporting guide](SECURITY.md) for sensitive issues.
- Preserve upstream notices and the project’s [license](LICENSE). Explain changes to forked sources in the pull request.
