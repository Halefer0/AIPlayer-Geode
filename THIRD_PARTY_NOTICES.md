# Third-party notices

## Predictive Input Buffer runtime simulator

The files `src/Simulator.hpp`, `src/Simulator.cpp`, and
`src/generated/PlayerStateCopy.inc` are adapted from
[ZakME/GDPredictiveInputModGeode](https://github.com/ZakME/GDPredictiveInputModGeode),
copyright their respective author(s), and are distributed under the GNU General
Public License version 3. The full license text is in
`THIRD_PARTY_LICENSES/GPL-3.0.txt`.

The AI Player project incorporates this GPL-3.0-covered simulator and is
therefore distributed under GPL-3.0 for the combined work.

## Prediction branch isolation

The simulator's object snapshot/restore behavior follows the publicly documented
design approach used by [Afterflow](https://github.com/afterflow-gd/afterflow):
restore level objects touched by a ghost simulation before evaluating another
candidate. No Afterflow source files are copied into this project.
