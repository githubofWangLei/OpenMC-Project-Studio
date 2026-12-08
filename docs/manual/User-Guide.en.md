# OpenMC Project Studio

**User Guide · 0.23.0 · English**

Start with the water-sphere model and follow a calculation through to the photon dose rate for a particular region and cooling time. Bold text identifies controls. File paths are relative to a single run unless otherwise indicated.

![XY section of the public water sphere with a central isotropic neutron source](assets/water-sphere.svg)

*XY section of the public example. The circle is the vacuum boundary. Neutrons start at the centre and are emitted isotropically.*

| To do this | Read these sections |
|---|---|
| Run the example for the first time | [01 First run](#s01) → [02 Project files](#s02) → [05 Transport](#s05) |
| Build a model and define responses | [03 Geometry](#s03) → [04 Materials, sources and tallies](#s04) |
| Obtain activity, decay heat or shutdown dose rate | [06 Activation](#s06) → [07 Cell R2S](#s07) → [08 Mesh or instance R2S](#s08), or [09 D1S](#s09) |
| Track composition feedback and nuclide inventories | [10 Coupled depletion](#s10) |
| Generate weight windows or compare efficiency | [11 Weight windows](#s11) → [13 Advanced solvers and sources](#s13) |
| Inspect data, geometry or results | [12 Diagnostics](#s12) → [14 Results](#s14) → [15 Troubleshooting](#s15) |

Studio prepares and runs OpenMC models. Results Viewer reads the outputs. The available calculations depend on the selected kernel, Python API, nuclear data and geometry backend. The example teaches the controls. An application calculation also requires adequate statistics, suitable data and validation of the model.

<a id="s01"></a>

## 01 Configure the runtime and run the example

1. Start the Studio application from the extracted distribution. To change language, click **语言 / Language → English** or **简体中文**, then restart the application. Studio and the standalone viewer share the preference.
2. Click **File → Open .omcp…** and open `examples/water-sphere.omcp`. Use **File → Save As…** to make a working copy. In the left **Project → Project Configuration** panel, click **Choose Output Directory…** and select a writable folder.
3. Scroll down on the same page to **Runtime Configuration**. For WSL, click **Find Installed WSL Runtimes…**, select the distribution and kernel, then **Use This Runtime**. For local execution, choose **Native** and enter the Python interpreter with the OpenMC API installed and the corresponding OpenMC executable. Enter Linux paths as seen by the selected WSL distribution.
4. Click **Select Cross Section Index…** and select your `cross_sections.xml`. The chosen environment must be able to read the HDF5 files referenced inside it. Neutron data must cover the materials and temperatures in the model. Photon transport also requires photon interaction data for the elements present. Activation and depletion require a separate chain file. Supply the nuclear data appropriate to your calculation.
5. Click **Transport → Workflow** and choose **Standard neutron / photon transport**. Click **Preflight Check**. Read the `ready` or `blocked` result and the messages in the lower-right **Check Conversion** panel. Use one MPI rank for this first run. Click **Run Current Workflow**, then **Project → Run Log** to follow the batches and final status.
6. Click **Project → Open Results…** and select this run’s `results/results.json` or its last `statepoint.*.h5`. Choose tally 61, the neutron flux in cell 1. Check the particle, cell, raw mean, standard error and displayed units. The sphere has radius 5 cm and cell 1 has a volume of about 523.599 cm³. If the last task only checked or exported the input, return to step 5 to run transport.

**Find this run again.** Each job gets its own subdirectory under `runs/` in the export/run directory. Match the timestamp to the Run Log. Keep the complete directory so you can recover the normalization and open every stage later.

<a id="s02"></a>

## 02 Create, import and export projects

| Starting point | Where to click | What to check |
|---|---|---|
| Empty project | **File → New Project**. Enter a name, description and output directory on the **Project** tab, then **Save Project**. | Location of the saved `.omcp` and the run directory. |
| Studio project | **File → Open .omcp…**. Choose **Save As…** for a separate revision. | Referenced nuclear data, geometry and external source files. |
| OpenMC directory or ZIP | **File → Import Existing OpenMC Project…** or **Import OpenMC ZIP Archive…**. | Combined `model.xml` or separate geometry, materials and settings XML are supported. Tallies are optional. Verify material IDs, sources and any changed settings. |
| Geometry XML, H5M or Python | **File → Import…** and choose the matching format, or use **Geometry → Import Geometry**. | Geometry source, 3D preview and material mapping. Python extraction may execute the script. Select a model you authored or reviewed. |
| STEP/STP or BRep | **Geometry → Import Geometry**. Select the file and watch the import progress. | Expand the assembly and verify its occurrences and solids. Use the public `examples/heat-exchanger.step` to practise. |

**Export a runnable project**

1. Save the Studio project. Click **Project → Generate XML / Validate Configuration** to exercise model generation. In **Export Report**, read the status and output location.
2. Click **Project → Export Complete OpenMC Project…** and select a destination. Wait for the completion report. Check `model.py`, `project.json`, the launch scripts and generated XML. Check the source banks, geometry and conversion products needed by this model.
3. On the destination system, select the relevant OpenMC installation and locate the cross sections, chain and external files. A compiled source must match the runtime platform and OpenMC installation. Run a preflight before submitting transport.

**Recover unsaved work.** Use the automatic-recovery command on the **File** menu to open a session snapshot and save it under a new name. Studio takes periodic snapshots when a modified project is idle and its CAD state allows it.

<a id="s03"></a>

## 03 Build and check geometry

1. Open **Geometry** and expand the world and assembly tree. Choose hierarchy or material grouping to inspect parts or check assignments. Tree checkboxes control visibility. Right-click a body and open **Properties…** to inspect its cell ID, volume and material. Assign a project material to an editable solid. Use actual transport cell IDs when configuring tallies.
2. Use **Geometry → Create Box / Sphere / Cylinder / Cone** for primitives. In the **SimpleCAD** group create a rectangle, circle or polygon, then extrude it. Select the appropriate faces or bodies for push/pull, move, rotate, scale, patterns, splits, copies, fillets or chamfers. Loft needs at least two closed profiles. For a sweep select the section and path in tree order. Edit numeric parameters in the supplied form or JSON structures. CAD dimensions use **mm** and transport coordinates use **cm**.
3. Drag the middle button to rotate. Shift + middle button pans. Scroll to zoom. A left-to-right selection box encloses objects. A right-to-left box selects crossing objects too. Ctrl toggles a selection, Shift adds a box selection and Esc cancels. Fit, orthographic views, the grid, axes, source overlays and measurement are available in the viewport or geometry controls. F11 toggles full screen. The image control on the canvas exports a high-resolution view.
4. Select two solids and choose **Geometry → Union / Difference / Intersection**. Deleting an assembly removes its child occurrences. Save a revision first if you need the original model. Use **Edit → Undo CAD Edit / Redo CAD Edit** for CAD edits.
5. For native XML, select **Geometry → CSG Lattices, Periodic Boundaries and Materials…** to set up rectangular or hexagonal lattices, axial layers, paired planes or distributed fills. The same control maps original DAGMC volume IDs to materials in H5M mode. **Edit → Edit Original CSG XML…** edits the transport definition. Choose **Convert Current XML / H5M to Editable CAD** for BRep editing and check the conversion.
6. For editable CAD choose `openmc_xml` or `openmc_py` for GEOUNED, or `dagmc_h5m` for cad_to_dagmc. Configure the converter’s Python under **Project → Runtime Configuration**. Check the world bounds and H5M mesh size. H5M transport needs a DAGMC-enabled kernel.
7. Click **Geometry → Check Conversion**. Choose all or selected solids, then **Quick CAD Preflight** and **Trial CAD Conversion**. Double-click an issue to locate it. Run **Check Geometry Interference**, then **Export CAD in Selected Format…**. A rendered preview, per-body conversion and full transport test answer different geometry questions.

<a id="s04"></a>

## 04 Define materials, sources and tallies

**Materials.** Open **Materials**, select a library entry and click **Add from Library to Project**, or click **Custom Material…**. Double-click the project material to set its name, unique ID, density and units, nuclides or elements, and atomic or weight fractions. **Material Mixture / NCrystal…** accepts project materials with volume, weight or atom fractions, or an NCrystal configuration string. NCrystal needs support in the selected runtime. Return to the geometry tree and verify the material assignments.

**Particle sources.** Open **Particle Sources → Custom Source…**, or add a library template. Double-click the project source to set its particle, relative strength, spatial, angular and energy distributions. For a point source, enter position in cm and energy in eV. Other spatial distributions include surfaces, disks, boxes, cylinders and spheres. Toggle the source overlay in the CAD viewport to inspect supported shapes and directions. A file source, compiled source or complex distribution may have only a definition summary. Check **Active source definition**. `settingsXml` preserves imported source settings. `sources` uses the project source list.

**Create a response**

1. Click **Transport → Responses**. Select flux, spectrum, coupled or local heating, tritium production, damage energy, effective dose, absorption or a reaction/MT. Select the particle and a cell or regular mesh domain. Enter the applicable cell IDs, energy edges in eV, mesh counts and bounds in cm. Click **Add to Project Tally List**.
2. Click **Tally** and double-click the project entry. Check scores, nuclides, estimator and filter order. The editor also accepts precision triggers and perturbation derivatives. Imported tallies retain an XML editing mode. See **Help → Supported Tally Features** for the available scores and filters. Selecting an entry displays its full definition.
3. For cell-averaged flux or dose, click **Transport → Volumes → Add Volume Row**. Enter the **cell ID**, effective volume in cm³, and the volume standard error if known. Use **Use Volume from Selected CAD Body** for a complete editable solid. Account for parent clipping and repeated placements. Section 12 explains how to measure effective volumes with OpenMC. A mesh response uses the geometric volume of each bin.

**Dose quantity.** The built-in template applies ICRP-116 effective-dose coefficients. Select AP, PA, LLAT, RLAT, ROT or ISO to match the exposure geometry required for the study. Reporting another quantity such as ambient dose equivalent requires the corresponding response function and units. [OpenMC tally guide](https://docs.openmc.org/en/stable/usersguide/tallies.html)

<a id="s05"></a>

## 05 Run fixed-source or eigenvalue transport

1. Open a model and check its boundaries, materials, source and tallies. Under **Transport → Run Parameters**, select `fixed source` or `eigenvalue`. The public water sphere is a fixed-source example. Eigenvalue transport requires a suitable multiplying model and starting source.
2. Set particles per batch, batches, random seed and threads. For eigenvalue calculations set inactive batches and retain active batches for scoring. Check fission-source convergence using suitable source diagnostics such as entropy. Enable **Coupled photon transport** when needed. **Temperature, Resonance and Transport Options…** includes temperature treatment, resonance scattering, probability tables and event-based transport.
3. Click **Transport → Workflow → Standard neutron / photon transport**. For a fixed source enter the physical total source rate in s⁻¹. Enter zero for per-source results. The strengths of the source entries determine their relative contributions. Particles per batch controls sampling. To normalize an eigenvalue calculation to power, see section 13.
4. Select `subprocess` for the standard OpenMC executable or `library` for a separate worker that loads libopenmc. MPI uses standard transport with `subprocess`, an MPI-enabled kernel and `mpiexec`. Set ranks on **Workflow** and threads on **Run Parameters**. Click **Preflight Check**, review errors and warnings, then **Project → Run Simulation**.
5. Open **Project → Run Log** to inspect the current session and prior jobs. In library mode, use **Debug** to pause, continue, advance one batch or save a Statepoint at a batch boundary. Click **Stop Simulation** to stop. For a compatible checkpoint use **Project → Restart from Checkpoint…**. Select a Statepoint with its source bank and set a target batch count greater than the saved batch.
6. Open the final completed `statepoint.*.h5` or `results/results.json`. Under **Response Table**, select the score, nuclide and bin. Compare raw and engineering values. Cell-averaged flux requires the effective volume. Physical rates also require source normalization. Keep `project.json`, `run-manifest.json` and `results/tally-results.csv`.

**Interpretation.** Check zero-score bins and high relative errors before quoting a result. Test statistical stability with more active histories. NRT damage estimates also require applicable displacement energy and atomic density. For TBR, document the source normalization and volume included in the tally.

<a id="s06"></a>

## 06 Calculate cell activation and cooling

Independent activation uses the neutron group fluxes and microscopic cross sections calculated for the initial composition, then integrates the inventory over the schedule. Choose it for activity and decay heat under a prescribed irradiation. For neutron-field feedback as composition changes, use section 10.

1. In **Transport → Run Parameters** select `fixed source`. Check the irradiation source emits neutrons in the intended region. In **Transport → Workflow**, choose **Cell activation and cooling** and use one MPI rank. Ensure the selected cross sections and chain cover the starting nuclides and important reaction paths.
2. Click **Transport → Activation / R2S → Select Activation Chain…**. Select the chain XML and enter material or assembly cell IDs in **Activation cell IDs**. Under **Activation neutron groups**, select the default 0–100 MeV single group, a named structure, or custom edges. Custom edges are in eV and must be finite, nonnegative, strictly increasing and cover the required energy range.
3. Enter each **step duration**, its unit (s, min, h, d or a), the base neutron source rate and the relative multiplier. Actual rate equals base rate times multiplier. Click **Add Irradiation / Cooling Step** to add a row. Cooling has zero source rate. The water-sphere example uses 30 s of irradiation followed by 10 s of cooling. The second row is 10 s at zero rate. Its end is 40 s from the beginning and 10 s after shutdown.
4. For a known single cell, enter the effective volume under **Transport → Volumes**. Otherwise inspect the regions, sampled volumes and their errors. Return to **Workflow → Preflight Check → Run Current Workflow**. The dedicated activation controls under **Variance Reduction → Standard Transport** also let you set irradiation-neutron windows and run activation.
5. Open `activation-results.json`. Under **Activation / Cooling**, select the activation cell and **Activity / Bq** or **Decay heat / W**. Check time index and cumulative seconds. Time zero represents the initial state. Review instance paths and volumes in `activation-regions.json`; retain the inventory in `activation-workflow/activation/depletion_results.h5`.

**Uncertainty.** This workflow uses the initial neutron field. The inventory table does not propagate Monte Carlo reaction-rate uncertainties. Examine the group statistics, chain reactions, volumes and integration step sizes separately. [OpenMC depletion and transmutation](https://docs.openmc.org/en/stable/usersguide/depletion.html)

<a id="s07"></a>

## 07 Calculate shutdown dose rate with cell R2S

R2S calculates irradiation transport and inventory first. For every requested step end it builds a decay-photon source and runs a separate photon calculation if the source is nonzero. The **activation region** determines which materials emit. The **detector region** determines where dose is scored.

1. Start from a copy of the activation model in section 06. Use a continuous-energy fixed neutron source, a chain with decay-photon spectra and photon interaction data for the model elements. Under **Transport → Workflow**, select **R2S shutdown-photon transport**.
2. In **Activation / R2S**, verify cell IDs, neutron groups and the irradiation/cooling schedule. Select **End-of-step dose** on each requested row. For a reading 30 minutes after shutdown, select the end of a 30-minute zero-source step following the final irradiation. To include shutdown itself, also select the final irradiation step.
3. Under **Transport → Responses**, select **Effective dose response**, **Photon**, the exposure geometry and the detector cell ID or regular mesh. Click **Add to Project Tally List**. Enter the detector cell’s effective volume under **Transport → Volumes** if using a cell. Add this photon response even if the example already has a neutron flux or neutron dose tally.
4. Click **Workflow → Preflight Check**. After checking the chain, photon data, response, activation materials and selected times, click **Run Current Workflow**. The Run Log shows irradiation-neutron transport, inventory calculation and decay-photon transport. Inspect the activity at the relevant time in `activation-results.json`.
5. Open `workflow-results.json` in the viewer. Select the step end under **Cooling time**, then the photon response and scoring region in **Response Table**. Read units and transport/volume standard errors. Each active step end has an `activation-workflow/photon_transport/time_N/` directory. Its `photon-source.json` records cumulative seconds and the photon emission rate, and `results/tally-results.csv` holds the responses.

**Zero-source times and normalization.** The status `zero_decay_photon_source` means that step produced no photon transport result. Check the inventory, chain spectra and requested time before interpreting it. To report time after shutdown, subtract the irradiation end time from the cumulative time. Engineering results already include the photon emission rate for that step.

<a id="s08"></a>

## 08 Resolve activation by mesh or cell instance

**Mesh R2S** resolves irradiation within a large material region. Each material present in a mesh element has a separate inventory. Use sufficient neutron histories and material-volume samples for the chosen resolution.

1. Follow section 07 to prepare the neutron source, chain, photon response, times and detector volume. Go to **Project → Calculation Tools → Solvers and Activation → Materials and Schedule**. If this dedicated schedule contains rows, it supplies source rates, multipliers and selected times. Leave it empty to use the Transport schedule.
2. Under **Spatial Mesh**, enter counts for each axis; enable explicit bounds if needed and enter global lower/upper coordinates in cm. The activation mesh must lie within modeled space. Set the ray sample count for mesh material volumes with small material fractions in mind. The photon detector may use a different mesh.
3. Click **Depletion and Shutdown Photons → Run Mesh R2S**. In **Task Results**, inspect `mesh-inventory.csv` by time, zero-based mesh element, material ID, volume, activity and decay heat. Open the appropriate `mesh-photons-N/` response. The first two stages are in `mesh-neutron/` and `mesh-inventory/`.

**Instance R2S** separates repeated occurrences of a cell exposed at different locations.

1. Under **Depletion and Shutdown Photons**, select or type a material cell ID and click **Add Cell**. To select a specific instance, enter its zero-based index. Supply its effective volume in cm³ or leave volume sampling active. Check which instances an unspecified index includes before entering a volume. Match the target occurrence to the actual assembly path.
2. Set the volume sample count on **Spatial Mesh**. Click **Run Nested / Repeated Cell Instance R2S**. Review occurrence paths, bounds and effective volumes in `instance-regions.json` and the inventory in `instance-inventory.csv`. Each positive-source step has its own result in `instance-photons-N/`.
3. If an instance cannot be bounded, a small region receives insufficient samples, or the runtime cannot supply the required instance source, read the task log. An alternative is mesh R2S with bounds covering the intended region. Keep the detector and normalization identical when comparing methods. [OpenMC decay-source guide](https://docs.openmc.org/en/stable/usersguide/decay_sources.html)

<a id="s09"></a>

## 09 Calculate shutdown dose rate with D1S

D1S scores photons by parent nuclide during one coupled neutron–photon calculation. Time correction factors then produce responses for multiple step ends. Check whether direct activation adequately represents the reactions and decay chains that dominate your response.

1. Under **Transport → Run Parameters**, select `fixed source` in a continuous-energy model. Define a neutron irradiation source on **Particle Sources**. An independent source identifies the emitted particle. A compiled source needs an explicit `particle=neutron` declaration in its project entry and a library built for the runtime. The solver checks the irradiation particle type.
2. Under **Transport → Activation / R2S**, select a chain with decay-photon spectra, enter irradiation and cooling steps, and select **End-of-step dose** on each required row. Check whether a dedicated schedule under **Project → Calculation Tools → Solvers and Activation → Materials and Schedule** overrides these settings. D1S uses parent-specific time factors; the activation-neutron group grid is unused.
3. Under **Transport → Responses**, choose **Effective dose response**, **Photon**, the exposure geometry and detector cell or regular mesh. Click **Add to Project Tally List**. For cell-average dose enter the detector volume under **Volumes**. The initial materials and chain must produce a direct activation parent with photon emission.
4. Click **Project → Calculation Tools → Solvers and Activation → Depletion and Shutdown Photons → Run D1S**. An equivalent dedicated launcher is under **Transport → Variance Reduction → D1S**. The generic **Run Simulation** action runs the workflow selected on the Workflow tab.
5. After completion, click **Task Results → View D1S Responses by Time…**, or open `d1s-responses.csv` from the run directory in Results Viewer. Select **D1S evaluation time**, then the tally, nuclide and bin. Preserve the time, units, mean and standard error when exporting.

**Three files serve different purposes.** `statepoint.*.h5` holds parent-resolved scores, `d1s-time-factors.json` holds the factors, and `d1s-responses.csv` identifies corrected results by `timeIndex`, `time_s` and `unit`. Without detector volume a dose response can retain a volume-integrated unit such as `pSv cm3/s`. Supply the effective volume to report a cell-average dose rate. The corrected response already includes the schedule’s source rates. [OpenMC D1S method](https://docs.openmc.org/en/stable/usersguide/decay_sources.html)

<a id="s10"></a>

## 10 Run coupled depletion and restart an inventory

Coupled depletion updates the transport calculation as composition changes, at the stages specified by the integrator. Choose a fixed-source transmutation model or a multiplying eigenvalue model for power normalization.

1. Prepare a continuous-energy model with suitable reaction and decay data. Select the run mode under **Transport → Run Parameters**. Under **Solvers and Activation → Multigroup and Random Ray**, clear the option to use a specified multigroup library. The water sphere is suitable for a fixed-source exercise.
2. Go to **Project → Calculation Tools → Solvers and Activation → Materials and Schedule**. Check **Depletable** for each material to be tracked and enter its **total effective volume (cm³)** over all its depletable occurrences. Verify the material ID and chain nuclides. Splitting a repeated material by instance divides its total volume equally; verify this suits the geometry.
3. Click **Add Time Step**. Fill duration and unit for each row. For fixed source enter base neutron rate (n/s) and multiplier. A dedicated schedule overrides Transport’s schedule. For power normalization enter **actual total power in W** on every row of this table. Power does not use the source-rate multiplier. Use zero for cooling. For transfers or feed, click **Add Transfer / Feed**, enter material, component, rate and destination as applicable. Transfers use 1/s and external feed/removal uses g/s.
4. Click **Depletion and Shutdown Photons**, browse for the chain or inherit the Transport setting, then choose predictor or CE/CM. Under **Depletion normalization** use fixed neutron source rate for fixed source, or fission-Q power or deposited-energy power for an eigenvalue model. The power methods use different energy responses; energy-deposition normalization requires appropriate heating data and photon physics.
5. Click **Run Transport-Coupled Depletion by Time Step**. Inspect material activity and files under **Task Results**. In `depletion-inventory.csv`, filter by `time_s`, material and nuclide to read the atom counts. Retain `depletion_results.h5` as the full history for a restart.
6. To continue, browse to the earlier `depletion_results.h5` in the optional inventory restart field. Enter only the additional steps. Keep material IDs, chain nuclide order and effective volumes compatible. Run in the new task directory and verify the original history, first appended step and final cumulative time. For transport-particle restart, use the Statepoint procedure in section 05. [OpenMC depletion normalization and integration](https://docs.openmc.org/en/stable/usersguide/depletion.html)
