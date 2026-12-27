# Publish Bar on GitHub

Make the three-monitor i3 panel inspectable and reproducible for i3 users and Blood developers. Show the live desktop, explain the measurements and provide a safe way to build and test before anyone changes i3.

## Scope and decisions

The starting checkout was clean, with eleven unpublished commits on main and no remote. The organization had no repository named bar. The owner chose public visibility for blood-stack/bar. Preserve the application, test behavior, qualified executable, desktop and unrelated dotfiles. No hosted demo, versioned package release or license grant exists.

## Progress

- [x] Check ownership, visibility, package manifests, build scripts and benchmark evidence.
- [x] Review every source tree and commit header before publication. Back up the complete unpublished history privately. Substitute the current synthetic media profile path in the three affected historical trees and use the author's GitHub no-reply address. Verify identical source at the tip.
- [x] Capture the two live BloodBar windows with maim by X11 window ID. Review the PNGs for content and privacy.
- [x] Update README.md, link the evidence and assemble a social preview from the real panel.
- [x] Verify the documented build in a clean source export, check links and images, and gate the exact staged tree.
- [x] Configure origin for blood-stack/bar and verify the public About text and eleven topics. Check the publication receipt after the first push as described below.

## Verification and review

Every original tree passed `privacy-gate check --tree`. The supplementary `audit-public-history --plain` also checked commit headers and identified the personal author address and a home path in one historic test blob. After sanitization the only matches were the GitHub no-reply identity. Direct inspection checked every author and committer and found no email or home path in the source trees. `git bundle verify`, `git fsck --no-dangling` and the tip-to-tip `git diff --exit-code` exited 0. All eleven messages, dates, parent relationships and merge order were retained.

Review the panels at full size and the preview at 400 pixels wide. Compare the README numbers with docs/benchmarks.md. Run the build and isolated tests without activating a bar. Verify both Git remote URLs and the remote SHA before reporting publication. Social preview upload is manual in repository settings. Revert presentation changes with a follow-up commit and edit repository metadata independently. The private original bundle stays outside the public tree. Publishing is irreversible for anyone who has copied the repository.

## Delivery evidence

The publication commit is `docs: present Bar on GitHub`. Both Git URLs point at the new public repository. The initial `git fetch origin` and `git ls-remote --heads origin` exited 0 with no remote branches to rebase onto. The GitHub API returned the requested description, eleven topics, public visibility and no homepage. No release or badge was added.

- A clean source export passed `scripts/headers`, `scripts/build` and `scripts/check`. The binary matched the SHA-256 in the [benchmark report](../docs/benchmarks.md). Xvfb produced nonfatal keyboard symbol warnings.
- `scripts/idle`, `scripts/qualify --quick` and `scripts/switch status` exited 0. The prior release measurements remain the source for the README. The full qualification was not repeated.
- The README gate returned `pass_no_change`. All 21 link and image references resolved. The two PNGs match the captured window bytes. The 1280 × 640 preview is 103,099 bytes and the title and pitch are readable at 400 × 200.
- All eleven outgoing trees and the staged tree passed the privacy gate. Use `git ls-remote origin refs/heads/main` and `gh repo view blood-stack/bar` for the final receipt. Compare the public README and all three PNGs with the committed files. The receipt belongs in the delivery message so it can identify this commit.
