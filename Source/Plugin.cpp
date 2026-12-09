#include "RiSyncProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RiSyncProcessor();
}
