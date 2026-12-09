"""Create the compact teaching chain used by the water activation examples."""

import argparse
from pathlib import Path
from openmc.deplete import Chain


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("full_chain", type=Path, help="ENDF/B-VIII.1 fast-spectrum depletion chain XML")
    parser.add_argument("output", type=Path, help="new file, e.g. water-chain.xml")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new output file.")
    chain = Chain.from_xml(args.full_chain).reduce(["H1", "O16"], level=3)
    if "photon" not in chain["N16"].sources:
        parser.error("The chain must include the N16 decay-photon spectrum.")
    chain.export_to_xml(args.output)
    print(f"Wrote {len(chain.nuclides)} nuclides to {args.output}")


if __name__ == "__main__":
    main()
