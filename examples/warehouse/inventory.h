// Copyright 2026 Laurence Bradshaw

#pragma once
#include <watchtower/registry.h>

#include <map>
#include <mutex>
#include <string>

namespace warehouse
{

class inventory
{
public:
    explicit inventory( watchtower::registry& checks );

    void receive( const std::string& sku, int quantity );
    bool reserve( const std::string& sku, int quantity );
    void release( const std::string& sku, int quantity );
    void ship( const std::string& sku, int quantity );
    void refund( const std::string& sku, int quantity );

    int reserved_units() const;
    int shipped_units() const;

private:
    struct level
    {
        int on_hand  = 0;
        int reserved = 0;
        int received = 0;
        int shipped  = 0;
    };

    watchtower::rule    levels_rule();
    watchtower::rule    conserved_rule();
    watchtower::verdict levels_valid() const;
    watchtower::verdict stock_conserved() const;

    mutable std::mutex           mutex_;
    std::map<std::string, level> levels_;

    // Declared last, so the rules are removed before the state they read is destroyed.
    watchtower::registration levels_check_;
    watchtower::registration conserved_check_;
};

} // namespace warehouse
