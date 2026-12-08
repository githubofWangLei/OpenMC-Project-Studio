# Reused CSG engine

These seven Python modules originated in the team's OpenMCGeometryStudio11
geometry viewer. The source manifest identifies the imported revision by file.
They implement the existing `boundary-v3` surface-first reconstruction,
conservative instance bounds, Universe transforms and empty-region auditing.

The host's Qt/C++/OpenCASCADE UI remains native. An isolated Python worker uses
these modules to produce display triangles. Display triangles never replace
the original CSG input or certify editable CAD solids or interference checks.

`source-manifest.json` records SHA-256 hashes of the copied source files.
NumPy, SciPy and VTK remain external runtime dependencies with their own licenses.
