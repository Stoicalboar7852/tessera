#include "statusoverlay.h"

#include "streaming/session.h"

// SDL_USEREVENT code, apart from upstream's (0 and 100-105 in session.cpp) and multidisplay.cpp's
#define SDL_CODE_TESSERA_CLEAR_STATUS 0x5411

namespace tessera {

namespace {

constexpr Uint32 kStatusMs = 10000;

// Every message's number, across sessions, so a late timer event never clears a later message (main thread only)
int s_LastGeneration = 0;

}

StatusOverlay::StatusOverlay(Session* session)
    : m_Session(session)
{
}

StatusOverlay::~StatusOverlay()
{
    stop();
}

void StatusOverlay::show(const QString& text, bool append)
{
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Tessera: %s", qPrintable(text));

    m_Text = (append && m_Timer != 0 && !m_Text.isEmpty()) ? m_Text + QLatin1Char('\n') + text : text;

    // The gamepad mouse mode message uses the same overlay and stays until that mode ends
    if (m_Session->m_MouseEmulationRefCount > 0) {
        return;
    }

    Overlay::OverlayManager& overlay = m_Session->getOverlayManager();
    overlay.updateOverlayText(Overlay::OverlayStatusUpdate, m_Text.toUtf8().constData());
    overlay.setOverlayState(Overlay::OverlayStatusUpdate, true);
    m_Pending = m_Session->m_VideoDecoder == nullptr;

    if (m_Timer != 0) {
        SDL_RemoveTimer(m_Timer);
    }
    m_Generation = ++s_LastGeneration;
    m_Timer = SDL_AddTimer(kStatusMs, clearTimer, reinterpret_cast<void*>(static_cast<intptr_t>(m_Generation)));
}

bool StatusOverlay::handleEvent(const SDL_Event& event)
{
    // A message shown before stream 0's renderer existed is drawn once it does
    if (m_Pending && m_Session->m_VideoDecoder != nullptr) {
        m_Pending = false;
        m_Session->getOverlayManager().setOverlayTextUpdated(Overlay::OverlayStatusUpdate);
    }

    if (event.type != SDL_USEREVENT || event.user.code != SDL_CODE_TESSERA_CLEAR_STATUS) {
        return false;
    }
    if (static_cast<int>(reinterpret_cast<intptr_t>(event.user.data1)) == m_Generation && m_Timer != 0) {
        m_Timer = 0;
        m_Pending = false;
        m_Text.clear();
        if (m_Session->m_MouseEmulationRefCount == 0) {
            m_Session->getOverlayManager().setOverlayState(Overlay::OverlayStatusUpdate, false);
        }
    }
    return true;
}

void StatusOverlay::stop()
{
    if (m_Timer != 0) {
        SDL_RemoveTimer(m_Timer);
        m_Timer = 0;
    }
    m_Pending = false;
    m_Text.clear();
}

Uint32 StatusOverlay::clearTimer(Uint32, void* param)
{
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_TESSERA_CLEAR_STATUS;
    event.user.data1 = param;
    SDL_PushEvent(&event);
    return 0;
}

}
