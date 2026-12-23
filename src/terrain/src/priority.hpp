#pragma once

namespace gsg::terrain {

/// From now on the calling thread runs only on cores that the window's thread
/// doesn't want. For threads started for one piece of background work: a
/// thread that others use later would keep the lower priority. Does nothing
/// outside Windows, where only the tests run.
void give_way_to_window() noexcept;

}  // namespace gsg::terrain
