#include "LayoutWatch.h"

LayoutWatch* LayoutWatch::it()
{
    static LayoutWatch one;
    return &one;
}
