# Stage unit fixtures

The `s*/` directories contain source inputs for stage unit/integration tests,
including intentionally invalid C++ hardware descriptions and cases that are
only expected to reach a particular compiler stage. Tests refer to these paths
from the `rtlzz/` working directory.

`bash regression.sh full` runs the stage tests that use these sources.
The differential harness only scans complete designs under `testv2/fixtures/`.
Put complete combinational regression tops under `testv2/fixtures/`, and complete
pipeline regression tops under `testv2/fixtures/pipeline_misc/`.
