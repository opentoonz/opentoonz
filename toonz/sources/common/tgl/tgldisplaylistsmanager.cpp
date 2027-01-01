

// TnzCore includes
#include "tsmartpointer.h"

// tcg includes
#include "tcg/tcg_list.h"

#include "tgldisplaylistsmanager.h"

//***********************************************************************************************
//    TGLDisplayListsManager  implementation
//***********************************************************************************************

TGLDisplayListsManager *TGLDisplayListsManager::instance() {
  static TGLDisplayListsManager theInstance;
  return &theInstance;
}

//-----------------------------------------------------------------------------------

size_t TGLDisplayListsManager::storeProxy(TGLDisplayListsProxy *proxy) {
  return m_proxies.push_back(ProxyReference(proxy));
}

//-----------------------------------------------------------------------------------

void TGLDisplayListsManager::attachContext(size_t dlSpaceId, TGlContext context) {
  m_proxyIdsByContext.insert(std::make_pair(context, dlSpaceId));
  ++m_proxies[dlSpaceId].m_refCount;
}

//-----------------------------------------------------------------------------------

void TGLDisplayListsManager::releaseContext(TGlContext context) {
  auto it = m_proxyIdsByContext.find(context);

  assert(it != m_proxyIdsByContext.end());
  if (it == m_proxyIdsByContext.end()) return;

  auto dlSpaceId = it->second;
  if (--m_proxies[dlSpaceId].m_refCount <= 0) {
    // Notify observers first
    observers_container::const_iterator ot, oEnd = observers().end();
    for (ot = observers().begin(); ot != oEnd; ++ot)
      static_cast<Observer *>(*ot)->onDisplayListDestroyed(dlSpaceId);

    // Then, destroy stuff
    if (!m_proxies[dlSpaceId].m_proxy) delete m_proxies[dlSpaceId].m_proxy;
    m_proxies.erase(dlSpaceId);
  }

  m_proxyIdsByContext.erase(it);
}

//-----------------------------------------------------------------------------------

size_t TGLDisplayListsManager::displayListsSpaceId(TGlContext context) {
  auto it = m_proxyIdsByContext.find(context);
  return (it == m_proxyIdsByContext.end()) ? -1 : it->second;
}

//-----------------------------------------------------------------------------------

TGLDisplayListsProxy *TGLDisplayListsManager::dlProxy(int dlSpaceId) {
  return m_proxies[dlSpaceId].m_proxy;
}
