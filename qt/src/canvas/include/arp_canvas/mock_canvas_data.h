#ifndef ARP_CANVAS_MOCK_CANVAS_DATA_H
#define ARP_CANVAS_MOCK_CANVAS_DATA_H

#include "canvas_document.h"
#include "signal_point_records.h"

#include <QList>

namespace arp {
namespace canvas {

class MockCanvasData {
public:
    static void fillSampleDocument(CanvasDocument *document);
    static void fillSamplePointTables(QList<RtAnalogRow> *analog,
                                      QList<RtDigitalRow> *digital,
                                      QList<RtControlRow> *control,
                                      QList<RtPowerRow> *power,
                                      QList<ArpSetRow> *set);
};

} // namespace canvas
} // namespace arp

#endif
