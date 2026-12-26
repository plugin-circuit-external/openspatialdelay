/*
    JUCE's OSC module without a network: a WCLAP can open no socket, and the kit's JUCE has none. Connecting fails, as it does
    natively when the port is taken.
*/

#include <juce_osc/juce_osc.h>

#include <juce_osc/osc/juce_OSCTypes.cpp>
#include <juce_osc/osc/juce_OSCTimeTag.cpp>
#include <juce_osc/osc/juce_OSCArgument.cpp>
#include <juce_osc/osc/juce_OSCAddress.cpp>
#include <juce_osc/osc/juce_OSCMessage.cpp>
#include <juce_osc/osc/juce_OSCBundle.cpp>

namespace juce
{
struct OSCReceiver::Pimpl {};
OSCReceiver::OSCReceiver() = default;
OSCReceiver::~OSCReceiver() = default;
bool OSCReceiver::connect (int) { return false; }
bool OSCReceiver::disconnect() { return true; }
void OSCReceiver::addListener (Listener<MessageLoopCallback>*) {}
void OSCReceiver::removeListener (Listener<MessageLoopCallback>*) {}

struct OSCSender::Pimpl {};
OSCSender::OSCSender() = default;
OSCSender::~OSCSender() = default;
bool OSCSender::connect (const String&, int) { return false; }
bool OSCSender::disconnect() { return true; }
bool OSCSender::send (const OSCMessage&) { return false; }
} // namespace juce
