# Changing the renderer's code

Read `reference_rules.md` in full and `reference_architecture.md`;
`reference_geometry.md` too for the tree and the walk.

- The core is `source/core/`, the plugins `source/plugins/`, the
  foundation `source/shared/`, `math/`, `sdf/` and `syntax/`
  (rules 35, 57). Adding or changing a plugin: `task_plugin.md`.
- Headers are documented, sources, tests and tools have no comments
  (rules 36, 43).
- Format every file you change:
  `clang-format -style=file:target/.clang-format -i <files>`, and
  remove empty lines inside functions by hand (rules 13, 38).
- Build one target at a time. While working, run only the stages that
  cover the change and skip the rest; this is encouraged, a stage
  that cannot be affected is not worth its wait:

  ```
  ninja -C output/build -j1 kodanuki_tests   # after make test configured it
  output/build/kodanuki_tests language walk  # only these stages
  ```

  A stage is named after its file in `target/tests/` (`language`,
  `tree`, `walk`, ...); without a name every stage runs. A failure
  prints `FAIL file:line: what`.
- When the task is done, always run the full suite once:

  ```
  make test
  make test CONFIG=target/configs/render_final.toml
  ```

  The second checks the build with the plugins it builds off left
  out; both must pass.
- After a change to the viewer, also run `make view-test`: the viewer's
  checks on the GPU (`target/tests/view/`, `kodanuki_view_tests`,
  stages named as above).
- `target/tools/lines.sh` counts the code lines, the core with the
  foundation and the plugins apart.
- `target/tools/within-noise.py` checks that a frame stays within noise
  of a baseline.
- `target/tools/compare.py` compares two frames.
