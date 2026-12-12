# Contributing to RetroBug

You can help by testing a game, explaining a confusing setup step, narrowing down a crash or sending a patch. You do not need a working build to submit a report.

## Start with a report or a proposal

[Search existing issues](https://github.com/Yebot32/Retro-bug/issues) for the game, error or feature. Add new evidence to a matching thread. For a change that affects several games, public behavior or the project architecture, [open a proposal](https://github.com/Yebot32/Retro-bug/issues/new/choose) before investing in a large patch. Describe the problem, the smallest change you would try and how someone else could verify it. Small fixes and documentation edits can go straight to a pull request.

**The maintainer reviews proposals and pull requests manually.** A proposal helps agree on direction. The implementation gets its own review. Passing checks does not merge a change.

## Send a pull request

1. Fork the repository and branch from the latest `main` in your fork.
2. Keep the change focused. Include a regression test for a bug when possible. Leave unrelated formatting and generated files out of the diff.
3. Run the relevant checks below. If you lack a particular device, describe what you could test and what still needs verification.
4. Open a pull request targeting `Yebot32/Retro-bug:main`. Link the issue, describe the user-visible effect and include short reproduction steps. Use a draft if you want feedback on unfinished work.
5. Reply to review comments and push revisions to the same branch. The maintainer decides what to merge.

## Choose a check

| Area | How to check it |
| --- | --- |
| Documentation | Preview the Markdown, follow the links you changed and check names against the app. |
| Save archives | Run the JDK-only test below. For device tests use disposable progress, reopen after import and verify Undo. |
| Android launcher and conversion | Run `bash tools/run_java_tests.sh` in Git Bash with the [Android build dependencies](README.md#help-improve-retrobug). Follow the [build workflow](.github/workflows/build-apk.yml) for guest libraries and APK preparation. |
| Shared CPU, memory or graphics | Use the [Linux host commands](.github/workflows/host-and-ios.yml) and `bash tools/check_layering.sh`. Include relevant device checks if available. |
| iOS | Follow the macOS steps in the [iOS workflow](.github/workflows/host-and-ios.yml). For gameplay reports include whether JIT was enabled. |

Run the archive tests from the repository root with JDK 17 or later.

```sh
javac -encoding UTF-8 -d build/save-tests android/shim/com/retrobug/shim/SaveArchive.java tools/java-tests/SaveArchiveTest.java
java -cp build/save-tests com.retrobug.shim.SaveArchiveTest
```

## Share reproducible evidence

For compatibility reports include the game version, RetroBug build, device, OS, steps and last working screen. Distinguish a title screen from a level that responds to input. For performance changes, compare the same scene and settings over a stated interval.

For save reports include source and destination versions, the exact error and whether the progress changed after reopening. File counts and archive size are useful. Do not upload personal saves, game APKs, OBB files, signing keys, account details or unfiltered logs. Use synthetic data for fixtures.

Contributions are covered by the project’s [Apache 2.0 license](LICENSE).
