// The start-up logos (.PSS movies) played natively.
#pragma once

class PS2Runtime;

namespace lcs
{
    void installMovieHooks(PS2Runtime &runtime);
    void setSkipIntroMovies(bool skip); // any thread
}
