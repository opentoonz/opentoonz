#pragma once

#ifndef TALIASEDOUTLINES_INCLUDED
#define TALIASEDOUTLINES_INCLUDED

#include "traster.h"

#include <vector>

#undef DVAPI
#undef DVVAR
#ifdef TROP_EXPORTS
#define DVAPI DV_EXPORT_API
#define DVVAR DV_EXPORT_VAR
#else
#define DVAPI DV_IMPORT_API
#define DVVAR DV_IMPORT_VAR
#endif

//! Transforms artwork without antialiasing (flat areas with hard edges) and
//! keeps it that way, without the jaggies of a closest pixel resampling.
/*!
  The edges of such artwork are staircases that stand for smooth outlines. The
  constructor rebuilds the outlines once, in source space. fill() moves them and
  redraws the areas between them, so that the steps fit the new pixel grid.

  Only colors of the source raster are drawn. Lines one pixel thick stay
  connected.
*/
class DVAPI TAliasedOutlines {
public:
  //! Supports TPixel32, TPixelCM32 and TPixelGR8 rasters.
  explicit TAliasedOutlines(const TRasterP &ras);

  //! False when the raster type is unsupported, or when it has too many edges
  //! to be flat artwork.
  bool isValid() const { return m_valid; }

  const TRasterP &getRaster() const { return m_ras; }

  //! Returns the \b rect area of the image whose corners are moved to the given
  //! points. Returns an empty pointer if the corners don't make a convex quad.
  TRasterP fill(const TPointD &p00, const TPointD &p10, const TPointD &p01,
                const TPointD &p11, const TRect &rect) const;

private:
  struct Vertex {
    TPointD m_pos;
    TPointD m_normal;      // Unit vector, towards the right side.
    float m_thinSide;      // 1: left area is thinner, -1: right area is.
    UCHAR m_thickness[2];  // In pixels, of the left and right areas.
    bool m_inner[2];       // The area is thin, and lies between thin areas.
  };

  // Piece of outline between two flat areas.
  struct Edge {
    int m_v0, m_v1;
    TUINT32 m_left, m_right;  // Pixel values
  };

  // Area made of a single pixel
  struct Dot {
    int m_edge;  // First of its four edges
    TUINT32 m_value;
  };

  class Builder;

  TRasterP m_ras;
  std::vector<Vertex> m_vertices;
  std::vector<Edge> m_edges;
  std::vector<Dot> m_dots;
  bool m_valid;
};

#endif  // TALIASEDOUTLINES_INCLUDED
