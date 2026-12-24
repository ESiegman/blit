#ifndef SENSOR_H
#define SENSOR_H

struct sensor {
    unsigned char id;
    double scale;
    unsigned char kind;
    int last;
    char label[28];
    int sum;
};

int read_sensor(unsigned char id);

#endif
