//  The two symbols that keep the *other* vital::SoundEngine out of an FX link.
//
//  There are two implementations of vital::SoundEngine in the tree
//  (synthesis/effects_engine/ and synthesis/synth_engine/) and their headers
//  declare the same surface on purpose - see the "OpenSynth fork patch" note in
//  either sound_engine.h.  Two of those declarations are defined *only* in the
//  synth copy:
//
//      SoundEngine::getFrequencyShifterMemory()
//      SoundEngine::getFrequencyShifterMemoryRate()
//
//  and common/synth_base.cpp calls both.  An FX build that links only the
//  effects object therefore leaves them undefined, and the linker goes looking
//  for them in the archive member that does define them - dragging in
//  synth_engine/sound_engine.obj and with it the *synth* SoundEngine.
//
//  That is fatal rather than noisy: these objects are not built with /Gy, so the
//  members are not COMDAT and the collision is LNK2005 (multiply defined), not
//  the LNK4006 "second definition ignored" that the object-order trick relies
//  on.  Measured on this tree, not assumed.
//
//  Defining them here - in a translation unit that is linked into the FX archive
//  and nowhere else - removes that reason to reach for the synth object.  The
//  remaining reasons are covered by the fact that the effects copy defines every
//  other member in the header; if one ever stops doing so the FX link fails
//  loudly, which is the behaviour we want.
//
//  The values are honest rather than arbitrary: the effects-only engine has no
//  frequency shifter memory to hand out (the chain still owns one, but the FX
//  product has no UI that visualises it), so nullptr / 0 says exactly that.

//  Explicit path, not "sound_engine.h": both copies share that basename and the
//  include-path order decides which one wins.  Spelling the directory out means
//  this file keeps working even if ERRA_SYNTH_LAYER_INCLUDES is ever reordered.
#include "effects_engine/sound_engine.h"

namespace vital {

  const StereoMemory* SoundEngine::getFrequencyShifterMemory() {
    return nullptr;
  }

  int SoundEngine::getFrequencyShifterMemoryRate() {
    return 0;
  }

} // namespace vital
