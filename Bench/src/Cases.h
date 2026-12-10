#pragma once

#include "Report.h"

namespace bench
{

class Session;

struct CaseDesc
{
    const char* id;
    const char* blurb;
    bool gpu;
    bool inAll;
    CaseResult (*run)(Session* session);
};

const CaseDesc* caseList(int& count);
const CaseDesc* findCase(const char* id);

} // namespace bench
