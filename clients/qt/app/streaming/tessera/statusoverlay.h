// Tessera: a message over the stream for a few seconds, in one-display sessions as in multi-display ones. It uses
// upstream's status overlay (the one that says "Poor connection to PC"). Phase 3 (the host's reasons for fewer
// streams, a stopped display) and Phase 4 (what the host didn't do about its monitors and input).
#pragma once

#include "SDL_compat.h"

#include <QString>

class Session;

namespace tessera {

class StatusOverlay
{
public:
    explicit StatusOverlay(Session* session);
    ~StatusOverlay();

    // Main thread: shows the text for 10 seconds. With append, it goes below a message that is still showing. A message
    // shown before stream 0's renderer exists is drawn once it does.
    void show(const QString& text, bool append = false);

    // Main thread, for every event of the session's loop: returns true if the event was the overlay's own
    bool handleEvent(const SDL_Event& event);

    // Main thread, as the session's windows go: the message and its timer end
    void stop();

private:
    static Uint32 clearTimer(Uint32 interval, void* param);

    Session* m_Session;
    QString m_Text;
    SDL_TimerID m_Timer = 0;
    int m_Generation = 0;
    bool m_Pending = false;
};

}
