#include "store_sim.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <ostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace storesim {

ModelConfig::ModelConfig(int totalDays,
                         int initialStock,
                         int orderBatchSize,
                         int leadTimeDays,
                         int lastOrderDay,
                         double profitPerUnit,
                         double orderFixedCost,
                         double holdingCostPerUnit)
    : totalDays_(totalDays),
      initialStock_(initialStock),
      orderBatchSize_(orderBatchSize),
      leadTimeDays_(leadTimeDays),
      lastOrderDay_(lastOrderDay),
      profitPerUnit_(profitPerUnit),
      orderFixedCost_(orderFixedCost),
      holdingCostPerUnit_(holdingCostPerUnit) {
    validate();
}

void ModelConfig::validate() const {
    if (totalDays_ <= 0) {
        throw std::invalid_argument("Горизонт моделирования должен быть положительным");
    }
    if (initialStock_ < 0) {
        throw std::invalid_argument("Начальный запас не может быть отрицательным");
    }
    if (orderBatchSize_ <= 0) {
        throw std::invalid_argument("Размер партии заказа должен быть положительным");
    }
    if (leadTimeDays_ <= 0) {
        throw std::invalid_argument("Срок доставки должен быть положительным");
    }
    if (lastOrderDay_ < 0 || lastOrderDay_ > totalDays_) {
        throw std::invalid_argument("Последний день оформления заказа вне горизонта моделирования");
    }
    if (profitPerUnit_ < 0.0 || orderFixedCost_ < 0.0 || holdingCostPerUnit_ < 0.0) {
        throw std::invalid_argument("Экономические коэффициенты не могут быть отрицательными");
    }
}

InventoryPolicy::InventoryPolicy(int threshold,
                                 int batchSize,
                                 int leadTimeDays,
                                 int lastOrderDay)
    : threshold_(threshold),
      batchSize_(batchSize),
      leadTimeDays_(leadTimeDays),
      lastOrderDay_(lastOrderDay) {
    if (threshold_ < 0) {
        throw std::invalid_argument("Порог заказа не может быть отрицательным");
    }
    if (batchSize_ <= 0) {
        throw std::invalid_argument("Размер партии заказа должен быть положительным");
    }
    if (leadTimeDays_ <= 0) {
        throw std::invalid_argument("Срок доставки должен быть положительным");
    }
    if (lastOrderDay_ < 0) {
        throw std::invalid_argument("Последний день оформления заказа не может быть отрицательным");
    }
}

bool InventoryPolicy::shouldOrder(int day, int closingStock, bool orderInTransit) const noexcept {
    return day <= lastOrderDay_ && !orderInTransit && closingStock <= threshold_;
}

DemandProfile::DemandProfile(std::string name, int maxDemand)
    : name_(std::move(name)), maxDemand_(maxDemand) {
    if (maxDemand_ < 0) {
        throw std::invalid_argument("Максимальный спрос не может быть отрицательным");
    }
}

std::vector<int> DemandProfile::generateSeries(std::mt19937_64& rng, int days) const {
    if (days <= 0) {
        throw std::invalid_argument("Длина серии спроса должна быть положительной");
    }

    std::uniform_int_distribution<int> distribution(0, maxDemand_);
    std::vector<int> series(static_cast<std::size_t>(days));
    for (int& value : series) {
        value = distribution(rng);
    }
    return series;
}

StoreSimulator::StoreSimulator(ModelConfig config, InventoryPolicy policy)
    : config_(std::move(config)), policy_(std::move(policy)) {}

SimulationResult StoreSimulator::simulate(const std::vector<int>& demandSeries) const {
    return run(demandSeries, false);
}

SimulationResult StoreSimulator::simulateDetailed(const std::vector<int>& demandSeries) const {
    return run(demandSeries, true);
}

SimulationResult StoreSimulator::run(const std::vector<int>& demandSeries, bool collectDaily) const {
    if (demandSeries.empty()) {
        throw std::invalid_argument("Серия спроса не может быть пустой");
    }

    int stock = config_.initialStock();
    bool orderInTransit = false;
    int orderArrivalDay = -1;
    int orderCounter = 0;

    SimulationResult result;
    result.dailyRecords.reserve(collectDaily ? demandSeries.size() : 0);

    long long stockDaySum = 0;
    double cumulativeProfit = 0.0;

    for (std::size_t index = 0; index < demandSeries.size(); ++index) {
        const int day = static_cast<int>(index) + 1;
        int delivery = 0;
        std::string orderStatus = "-";

        // 1. Утро: приём ранее оформленной поставки.
        if (orderInTransit && day == orderArrivalDay) {
            delivery = policy_.batchSize();
            stock += delivery;
            orderInTransit = false;
            orderArrivalDay = -1;
            orderStatus = "Поставка принята (+" + std::to_string(delivery) + " ед.)";
        }

        const int morningStock = stock;

        // 2. День: удовлетворение случайного спроса.
        const int demand = demandSeries[index];
        const int sold = std::min(stock, demand);
        const int lostSales = demand - sold;
        stock -= sold;

        result.totalDemand += demand;
        result.totalSales += sold;
        result.totalLostSales += lostSales;

        // 3. Вечер: начисление затрат на хранение.
        const double dayHoldingCost = stock * config_.holdingCostPerUnit();
        result.holdingCost += dayHoldingCost;
        stockDaySum += stock;

        // 4. Вечер: проверка условия дозаказа.
        bool orderPlaced = false;
        double dayOrderCost = 0.0;
        if (policy_.shouldOrder(day, stock, orderInTransit)) {
            orderInTransit = true;
            orderArrivalDay = day + policy_.leadTimeDays();
            ++orderCounter;
            orderPlaced = true;
            dayOrderCost = config_.orderFixedCost();
            result.orderCost += dayOrderCost;
            orderStatus = "Заказ #" + std::to_string(orderCounter) +
                          " (прибытие утром дня " + std::to_string(orderArrivalDay) + ")";
        } else if (orderInTransit) {
            orderStatus = "В пути (прибытие утром дня " +
                          std::to_string(orderArrivalDay) + ")";
        }

        const double dayRevenue = sold * config_.profitPerUnit();
        const double dayProfit = dayRevenue - dayOrderCost - dayHoldingCost;
        cumulativeProfit += dayProfit;

        if (collectDaily) {
            DailyRecord record;
            record.day = day;
            record.delivery = delivery;
            record.morningStock = morningStock;
            record.demand = demand;
            record.sold = sold;
            record.lostSales = lostSales;
            record.closingStock = stock;
            record.holdingCost = dayHoldingCost;
            record.orderCost = dayOrderCost;
            record.dailyProfit = dayProfit;
            record.cumulativeProfit = cumulativeProfit;
            record.orderPlaced = orderPlaced;
            record.orderNumber = orderPlaced ? orderCounter : 0;
            record.orderArrivalDay = orderArrivalDay;
            record.orderInTransit = orderInTransit;
            record.orderStatus = std::move(orderStatus);
            result.dailyRecords.push_back(std::move(record));
        }
    }

    result.numOrders = orderCounter;
    result.revenue = result.totalSales * config_.profitPerUnit();
    result.netProfit = result.revenue - result.orderCost - result.holdingCost;
    result.averageStock = static_cast<double>(stockDaySum) /
                           static_cast<double>(demandSeries.size());
    result.fillRate = (result.totalDemand > 0)
                          ? (100.0 * result.totalSales / result.totalDemand)
                          : 100.0;
    return result;
}

namespace {

double meanOf(const std::vector<double>& values) {
    return std::accumulate(values.begin(), values.end(), 0.0) /
           static_cast<double>(values.size());
}

double populationStdDev(const std::vector<double>& values, double mean) {
    double sum = 0.0;
    for (double value : values) {
        const double diff = value - mean;
        sum += diff * diff;
    }
    return std::sqrt(sum / static_cast<double>(values.size()));
}

struct StatAccumulator {
    std::vector<double> profits;
    std::vector<double> lostSales;
    std::vector<double> avgStocks;
    std::vector<double> orders;
    std::vector<double> sales;
    std::vector<double> demands;
    std::vector<double> fillRates;
    std::vector<double> revenues;
    std::vector<double> orderCosts;
    std::vector<double> holdingCosts;

    void reserve(std::size_t count) {
        profits.reserve(count);
        lostSales.reserve(count);
        avgStocks.reserve(count);
        orders.reserve(count);
        sales.reserve(count);
        demands.reserve(count);
        fillRates.reserve(count);
        revenues.reserve(count);
        orderCosts.reserve(count);
        holdingCosts.reserve(count);
    }

    void add(const storesim::SimulationResult& result) {
        profits.push_back(result.netProfit);
        lostSales.push_back(result.totalLostSales);
        avgStocks.push_back(result.averageStock);
        orders.push_back(result.numOrders);
        sales.push_back(result.totalSales);
        demands.push_back(result.totalDemand);
        fillRates.push_back(result.fillRate);
        revenues.push_back(result.revenue);
        orderCosts.push_back(result.orderCost);
        holdingCosts.push_back(result.holdingCost);
    }
};

} // namespace


MonteCarloEngine::MonteCarloEngine(ModelConfig config,
                                   std::vector<DemandProfile> demandProfiles,
                                   std::vector<int> thresholds,
                                   std::uint64_t seed)
    : config_(std::move(config)),
      demandProfiles_(std::move(demandProfiles)),
      thresholds_(std::move(thresholds)),
      seed_(seed) {
    if (demandProfiles_.empty()) {
        throw std::invalid_argument("Список профилей спроса не может быть пустым");
    }
    if (thresholds_.empty()) {
        throw std::invalid_argument("Список порогов заказа не может быть пустым");
    }
}

std::vector<AggregateStats> MonteCarloEngine::run(int numExperiments) {
    if (numExperiments <= 0) {
        throw std::invalid_argument("Количество экспериментов должно быть положительным");
    }

    std::vector<InventoryPolicy> policies;
    policies.reserve(thresholds_.size());
    for (int threshold : thresholds_) {
        policies.emplace_back(threshold,
                              config_.orderBatchSize(),
                              config_.leadTimeDays(),
                              config_.lastOrderDay());
    }

    std::vector<StoreSimulator> simulators;
    simulators.reserve(policies.size());
    for (const InventoryPolicy& policy : policies) {
        simulators.emplace_back(config_, policy);
    }

    std::mt19937_64 rng(seed_);
    std::vector<AggregateStats> results;
    results.reserve(demandProfiles_.size() * thresholds_.size());

    for (const DemandProfile& profile : demandProfiles_) {
        std::vector<StatAccumulator> accumulators(thresholds_.size());
        for (StatAccumulator& accumulator : accumulators) {
            accumulator.reserve(static_cast<std::size_t>(numExperiments));
        }

        for (int experiment = 0; experiment < numExperiments; ++experiment) {
            // Common Random Numbers: все пороги получают одинаковую серию спроса.
            const std::vector<int> demandSeries =
                profile.generateSeries(rng, config_.totalDays());

            for (std::size_t thresholdIndex = 0; thresholdIndex < simulators.size();
                 ++thresholdIndex) {
                const SimulationResult result =
                    simulators[thresholdIndex].simulate(demandSeries);
                accumulators[thresholdIndex].add(result);
            }
        }

        for (std::size_t thresholdIndex = 0; thresholdIndex < thresholds_.size();
             ++thresholdIndex) {
            const StatAccumulator& accumulator = accumulators[thresholdIndex];
            AggregateStats stats;
            stats.demandName = profile.name();
            stats.maxDemand = profile.maxDemand();
            stats.threshold = thresholds_[thresholdIndex];
            stats.numExperiments = numExperiments;

            stats.meanProfit = meanOf(accumulator.profits);
            stats.meanLostSales = meanOf(accumulator.lostSales);
            stats.meanAvgStock = meanOf(accumulator.avgStocks);
            stats.meanOrders = meanOf(accumulator.orders);
            stats.meanSales = meanOf(accumulator.sales);
            stats.meanDemand = meanOf(accumulator.demands);
            stats.meanFillRate = meanOf(accumulator.fillRates);
            stats.meanRevenue = meanOf(accumulator.revenues);
            stats.meanOrderCost = meanOf(accumulator.orderCosts);
            stats.meanHoldingCost = meanOf(accumulator.holdingCosts);
            stats.stdProfit = populationStdDev(accumulator.profits, stats.meanProfit);

            results.push_back(std::move(stats));
        }
    }

    return results;
}

std::size_t TextUtils::utf8Length(const std::string& str) {
    std::size_t length = 0;
    for (unsigned char ch : str) {
        // Символы-продолжения UTF-8 имеют старшие биты 10xxxxxx.
        if ((ch & 0xC0) != 0x80) {
            ++length;
        }
    }
    return length;
}

std::string TextUtils::padRight(const std::string& str, std::size_t width) {
    const std::size_t length = utf8Length(str);
    if (length >= width) {
        return str;
    }
    return str + std::string(width - length, ' ');
}

std::string TextUtils::padLeft(const std::string& str, std::size_t width) {
    const std::size_t length = utf8Length(str);
    if (length >= width) {
        return str;
    }
    return std::string(width - length, ' ') + str;
}

std::string TextUtils::formatDouble(double value, int precision) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(precision) << value;
    return stream.str();
}

void CsvExporter::exportToFile(const std::string& filename,
                               const std::vector<AggregateStats>& results) const {
    const std::filesystem::path path(filename);
    if (path.has_parent_path()) {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) {
            throw std::runtime_error("Не удалось создать каталог для CSV: " +
                                     path.parent_path().string());
        }
    }

    // Бинарный режим обеспечивает одинаковые переводы строк (LF) на всех платформах.
    std::ofstream out(filename, std::ios::binary);
    if (!out.is_open()) {
        throw std::runtime_error("Не удалось открыть файл для записи CSV: " + filename);
    }

    out << "Demand,MaxDemand,Threshold,MeanProfit,StdProfit,MeanLostSales,"
           "MeanAvgStock,MeanOrders,MeanFillRate,MeanRevenue,MeanOrderCost,"
           "MeanHoldingCost\n";

    for (const AggregateStats& result : results) {
        out << '"' << result.demandName << "\","
            << result.maxDemand << ','
            << result.threshold << ','
            << result.meanProfit << ','
            << result.stdProfit << ','
            << result.meanLostSales << ','
            << result.meanAvgStock << ','
            << result.meanOrders << ','
            << result.meanFillRate << ','
            << result.meanRevenue << ','
            << result.meanOrderCost << ','
            << result.meanHoldingCost << '\n';
    }

    if (!out.good()) {
        throw std::runtime_error("Ошибка записи CSV-файла: " + filename);
    }
}

namespace {

using storesim::AggregateStats;
using storesim::DailyRecord;
using storesim::SimulationResult;
using storesim::TextUtils;

std::string joinDays(const std::vector<int>& days) {
    if (days.empty()) {
        return "";
    }
    if (days.size() == 1) {
        return std::to_string(days.front());
    }

    std::ostringstream stream;
    for (std::size_t i = 0; i < days.size(); ++i) {
        if (i > 0) {
            if (i + 1 == days.size()) {
                stream << " и ";
            } else {
                stream << ", ";
            }
        }
        stream << days[i];
    }
    return stream.str();
}

std::string signedDouble(double value, int precision) {
    const std::string formatted = TextUtils::formatDouble(value, precision);
    return value > 0.0 ? "+" + formatted : formatted;
}

std::string percentChange(double delta, double base) {
    if (std::abs(base) < 1e-12) {
        return "0.0%";
    }
    const double percent = 100.0 * delta / std::abs(base);
    return (percent > 0.0 ? "+" : "") + TextUtils::formatDouble(percent, 2) + "%";
}

} // namespace


ConsoleReport::ConsoleReport(std::ostream& out) : out_(out) {}

void ConsoleReport::printBanner() const {
    out_ << "========================================================================================\n";
    out_ << "    КУРСОВАЯ РАБОТА: ИССЛЕДОВАНИЕ СПОСОБОВ ПОПОЛНЕНИЯ ТОВАРНЫХ ЗАПАСОВ (ВАРИАНТ № 10)\n";
    out_ << "========================================================================================\n";
}

void ConsoleReport::printSimulationStart(int numExperiments,
                                         const ModelConfig& config,
                                         std::uint64_t seed) const {
    out_ << "Запуск статистического моделирования методом Монте-Карло...\n";
    out_ << "Параметры: " << numExperiments << " экспериментов по "
         << config.totalDays() << " дней. Seed = " << seed << "\n";
}

void ConsoleReport::printControlExample(const ModelConfig& config,
                                        const InventoryPolicy& policy,
                                        const std::vector<int>& testDemands) const {
    StoreSimulator simulator(config, policy);
    const SimulationResult result = simulator.simulateDetailed(testDemands);

    out_ << "\n========================================================================================================================\n";
    out_ << "                         КОНТРОЛЬНЫЙ ПРИМЕР: ДЕМОНСТРАЦИЯ ЛОГИКИ МОДЕЛИ ("
         << testDemands.size() << " ДНЕЙ)\n";
    out_ << "========================================================================================================================\n";
    out_ << "Параметры: Порог заказа <= " << policy.threshold()
         << " ед., Партия = " << policy.batchSize()
         << " ед., Срок доставки = " << policy.leadTimeDays()
         << " дня (заказ вечером дня t -> утром t+" << policy.leadTimeDays() << ").\n";
    out_ << "Начальный остаток дня 1 = " << config.initialStock()
         << " ед. Доход = " << TextUtils::formatDouble(config.profitPerUnit(), 0)
         << " руб./ед., Заказ = " << TextUtils::formatDouble(config.orderFixedCost(), 0)
         << " руб., Хранение = " << TextUtils::formatDouble(config.holdingCostPerUnit(), 0)
         << " руб./ед. в конце дня.\n\n";

    out_ << TextUtils::padRight("День", 6)
         << TextUtils::padRight("Доставка", 10)
         << TextUtils::padRight("Склад-утро", 12)
         << TextUtils::padRight("Спрос", 8)
         << TextUtils::padRight("Продано", 9)
         << TextUtils::padRight("Потери", 8)
         << TextUtils::padRight("Остаток", 10)
         << TextUtils::padRight("Хранение", 10)
         << TextUtils::padRight("Заказ", 8)
         << TextUtils::padRight("Прибыль/день", 14)
         << TextUtils::padRight("Накопл.прибыль", 16)
         << "Статус заказа\n";
    out_ << std::string(120, '-') << "\n";

    std::vector<int> lostDays;
    std::vector<DailyRecord> orders;
    std::vector<int> blockedDays;

    for (const DailyRecord& record : result.dailyRecords) {
        if (record.lostSales > 0) {
            lostDays.push_back(record.day);
        }
        if (record.orderPlaced) {
            orders.push_back(record);
        }
        if (record.orderInTransit && !record.orderPlaced &&
            record.closingStock <= policy.threshold()) {
            blockedDays.push_back(record.day);
        }

        const std::string deliveryText =
            record.delivery > 0 ? "+" + std::to_string(record.delivery) : "0";

        out_ << TextUtils::padRight(std::to_string(record.day), 6)
             << TextUtils::padRight(deliveryText, 10)
             << TextUtils::padRight(std::to_string(record.morningStock), 12)
             << TextUtils::padRight(std::to_string(record.demand), 8)
             << TextUtils::padRight(std::to_string(record.sold), 9)
             << TextUtils::padRight(std::to_string(record.lostSales), 8)
             << TextUtils::padRight(std::to_string(record.closingStock), 10)
             << TextUtils::padRight(std::to_string(static_cast<int>(record.holdingCost)), 10)
             << TextUtils::padRight(std::to_string(static_cast<int>(record.orderCost)), 8)
             << TextUtils::padRight(std::to_string(static_cast<int>(record.dailyProfit)), 14)
             << TextUtils::padRight(std::to_string(static_cast<int>(record.cumulativeProfit)), 16)
             << record.orderStatus << "\n";
    }

    out_ << std::string(120, '-') << "\n";
    out_ << "ИТОГИ КОНТРОЛЬНОГО ПРИМЕРА ЗА " << testDemands.size() << " ДНЕЙ:\n";
    out_ << "  - Всего поступило спроса: " << result.totalDemand << " ед.\n";
    out_ << "  - Продано единиц: " << result.totalSales << " ед. (Выручка: "
         << result.totalSales << " * " << TextUtils::formatDouble(config.profitPerUnit(), 0)
         << " = " << TextUtils::formatDouble(result.revenue, 2) << " руб.)\n";
    out_ << "  - Потерянный спрос: " << result.totalLostSales << " ед.";
    if (!lostDays.empty()) {
        out_ << " (из-за нехватки товара в дни " << joinDays(lostDays) << ")";
    }
    out_ << "\n";
    out_ << "  - Оформлено заказов: " << result.numOrders << " шт. (Затраты: "
         << result.numOrders << " * "
         << TextUtils::formatDouble(config.orderFixedCost(), 0) << " = "
         << TextUtils::formatDouble(result.orderCost, 2) << " руб.)\n";
    out_ << "  - Затраты на хранение суммарно: "
         << TextUtils::formatDouble(result.holdingCost, 2) << " руб.\n";
    out_ << "  - ИТОГОВАЯ ЧИСТАЯ ПРИБЫЛЬ: "
         << TextUtils::formatDouble(result.revenue, 2) << " - "
         << TextUtils::formatDouble(result.orderCost, 2) << " - "
         << TextUtils::formatDouble(result.holdingCost, 2) << " = "
         << TextUtils::formatDouble(result.netProfit, 2) << " руб.\n";

    out_ << "\nКлючевые выводы по контрольному примеру:\n";
    out_ << "  1) Доставка через " << policy.leadTimeDays() << " дня подтверждена: ";
    if (orders.empty()) {
        out_ << "заказы не оформлялись.\n";
    } else {
        for (std::size_t i = 0; i < orders.size(); ++i) {
            if (i > 0) {
                out_ << (i + 1 == orders.size() ? ", а также " : ", ");
            }
            out_ << "заказ вечером дня " << orders[i].day
                 << " прибыл утром дня " << orders[i].orderArrivalDay;
        }
        out_ << ".\n";
    }
    out_ << "  2) Блокировка повторных заказов работает: ";
    if (blockedDays.empty()) {
        out_ << "повторные заказы в пути не возникали.\n";
    } else {
        out_ << "в дни " << joinDays(blockedDays)
             << " остаток был <= " << policy.threshold()
             << ", но заказ не дублировался,\n"
             << "     так как предыдущий заказ уже находился в пути.\n";
    }
    out_ << "  3) Корректность начисления затрат: плата за хранение начисляется строго на фактический остаток в конце дня,\n";
    out_ << "     при нулевом остатке плата за хранение равна 0 руб.\n";
    out_ << "========================================================================================================================\n\n";
}

void ConsoleReport::printComparisonTable(const std::vector<AggregateStats>& results) const {
    const int numExperiments = results.empty() ? 0 : results.front().numExperiments;
    out_ << "\n========================================================================================================================\n";
    out_ << "                  ТАБЛИЦА РЕЗУЛЬТАТОВ ДЛЯ ШЕСТИ ВАРИАНТОВ ВХОДНЫХ ДАННЫХ ("
         << numExperiments << " СИМУЛЯЦИЙ ПО 365 ДНЕЙ)\n";
    out_ << "========================================================================================================================\n";
    out_ << TextUtils::padRight("№", 4)
         << TextUtils::padRight("Уровень спроса", 26)
         << TextUtils::padRight("Порог заказа", 15)
         << TextUtils::padLeft("Ср.прибыль (руб)", 18)
         << TextUtils::padLeft("Потер.продажи", 16)
         << TextUtils::padLeft("Ср.остаток(ед)", 16)
         << TextUtils::padLeft("Ср.заказов", 13)
         << TextUtils::padLeft("Fill Rate", 12)
         << "\n";
    out_ << std::string(120, '-') << "\n";

    int variantNumber = 1;
    for (const AggregateStats& result : results) {
        const std::string thresholdText = "<= " + std::to_string(result.threshold) + " ед.";
        out_ << TextUtils::padRight(std::to_string(variantNumber++) + ".", 4)
             << TextUtils::padRight(result.demandName, 26)
             << TextUtils::padRight(thresholdText, 15)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanProfit, 2), 18)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanLostSales, 2), 16)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanAvgStock, 2), 16)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanOrders, 2), 13)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanFillRate, 2) + "%", 12)
             << "\n";
    }
    out_ << std::string(120, '-') << "\n\n";

    out_ << "========================================================================================================================\n";
    out_ << "                                      ДЕТАЛИЗАЦИЯ ФИНАНСОВЫХ СТОИМОСТЕЙ (РУБЛИ)\n";
    out_ << "========================================================================================================================\n";
    out_ << TextUtils::padRight("№", 4)
         << TextUtils::padRight("Уровень спроса", 26)
         << TextUtils::padRight("Порог заказа", 15)
         << TextUtils::padLeft("Выручка (продажи)", 20)
         << TextUtils::padLeft("Затраты на заказы", 20)
         << TextUtils::padLeft("Затраты на хранение", 22)
         << TextUtils::padLeft("Чистая прибыль", 18)
         << "\n";
    out_ << std::string(125, '-') << "\n";

    variantNumber = 1;
    for (const AggregateStats& result : results) {
        const std::string thresholdText = "<= " + std::to_string(result.threshold) + " ед.";
        out_ << TextUtils::padRight(std::to_string(variantNumber++) + ".", 4)
             << TextUtils::padRight(result.demandName, 26)
             << TextUtils::padRight(thresholdText, 15)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanRevenue, 1), 20)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanOrderCost, 1), 20)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanHoldingCost, 1), 22)
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanProfit, 2), 18)
             << "\n";
    }
    out_ << std::string(125, '-') << "\n\n";
}

void ConsoleReport::printProfitChart(const std::vector<AggregateStats>& results) const {
    out_ << "========================================================================================\n";
    out_ << "                         ДИАГРАММА СРАВНЕНИЯ ПРИБЫЛИ ВСЕХ 6 ВАРИАНТОВ\n";
    out_ << "========================================================================================\n";

    double maxProfit = 0.0;
    for (const AggregateStats& result : results) {
        maxProfit = std::max(maxProfit, result.meanProfit);
    }
    if (maxProfit <= 0.0) {
        maxProfit = 1.0;
    }

    const int maxBarWidth = 45;
    int variantNumber = 1;
    for (const AggregateStats& result : results) {
        const int barLength = static_cast<int>((result.meanProfit / maxProfit) * maxBarWidth);
        const std::string bar(static_cast<std::size_t>(std::max(0, barLength)), '#');

        std::ostringstream demandLabel;
        demandLabel << "U[0," << result.maxDemand << "]";
        const std::string label = "Вар." + std::to_string(variantNumber++) + ": " +
                                  demandLabel.str() + " | <= " +
                                  std::to_string(result.threshold);

        out_ << TextUtils::padRight(label, 23) << " ["
             << TextUtils::padRight(bar, maxBarWidth) << "] "
             << TextUtils::padLeft(TextUtils::formatDouble(result.meanProfit, 1) + " руб.", 14)
             << "\n";
    }
    out_ << "========================================================================================\n\n";
}

void ConsoleReport::printAnalyticalConclusion(const std::vector<AggregateStats>& results,
                                             const ModelConfig& config) const {
    out_ << "========================================================================================\n";
    out_ << "           ИССЛЕДОВАТЕЛЬСКАЯ ЧАСТЬ: СРАВНЕНИЕ ПОРОГОВ, ПОЯСНЕНИЯ И ОБЩИЙ ВЫВОД\n";
    out_ << "========================================================================================\n";
    if (results.empty()) {
        out_ << "Нет данных для анализа.\n";
        out_ << "========================================================================================\n\n";
        return;
    }

    std::vector<int> demandLevels;
    std::vector<int> thresholdLevels;
    for (const AggregateStats& result : results) {
        if (std::find(demandLevels.begin(), demandLevels.end(), result.maxDemand) ==
            demandLevels.end()) {
            demandLevels.push_back(result.maxDemand);
        }
        if (std::find(thresholdLevels.begin(), thresholdLevels.end(), result.threshold) ==
            thresholdLevels.end()) {
            thresholdLevels.push_back(result.threshold);
        }
    }

    auto findStats = [&results](int maxDemand, int threshold) -> const AggregateStats* {
        for (const AggregateStats& result : results) {
            if (result.maxDemand == maxDemand && result.threshold == threshold) {
                return &result;
            }
        }
        return nullptr;
    };
    auto findBest = [&results](int maxDemand) -> const AggregateStats* {
        const AggregateStats* best = nullptr;
        for (const AggregateStats& result : results) {
            if (result.maxDemand == maxDemand &&
                (best == nullptr || result.meanProfit > best->meanProfit)) {
                best = &result;
            }
        }
        return best;
    };

    int sectionNumber = 1;
    for (int maxDemand : demandLevels) {
        const AggregateStats* best = findBest(maxDemand);
        if (best == nullptr) {
            continue;
        }
        const double meanDemand = maxDemand / 2.0;
        out_ << sectionNumber++ << ". " << best->demandName
             << " (средний спрос = " << TextUtils::formatDouble(meanDemand, 1)
             << " ед./день):\n";
        out_ << "   - Наиболее выгодно правило с порогом <= " << best->threshold
             << " ед.: средняя прибыль = "
             << TextUtils::formatDouble(best->meanProfit, 2) << " руб.\n";
        out_ << "   - Потери продаж: " << TextUtils::formatDouble(best->meanLostSales, 2)
             << " ед., средний остаток: " << TextUtils::formatDouble(best->meanAvgStock, 2)
             << " ед., Fill Rate: " << TextUtils::formatDouble(best->meanFillRate, 2)
             << "%.\n";

        std::vector<const AggregateStats*> ordered;
        for (int threshold : thresholdLevels) {
            const AggregateStats* stats = findStats(maxDemand, threshold);
            if (stats != nullptr) {
                ordered.push_back(stats);
            }
        }
        if (ordered.size() >= 2) {
            out_ << "   - Сравнение соседних порогов:\n";
            for (std::size_t i = 1; i < ordered.size(); ++i) {
                const AggregateStats& previous = *ordered[i - 1];
                const AggregateStats& current = *ordered[i];
                const double deltaProfit = current.meanProfit - previous.meanProfit;
                const double deltaLost = current.meanLostSales - previous.meanLostSales;
                const double deltaStock = current.meanAvgStock - previous.meanAvgStock;
                const double deltaHolding =
                    current.meanHoldingCost - previous.meanHoldingCost;
                out_ << "     * <= " << previous.threshold << " -> <= " << current.threshold
                     << ": dProfit = " << signedDouble(deltaProfit, 2) << " руб. ("
                     << percentChange(deltaProfit, previous.meanProfit) << ")"
                     << ", dLost = " << signedDouble(deltaLost, 2) << " ед."
                     << ", dStock = " << signedDouble(deltaStock, 2) << " ед."
                     << ", dHolding = " << signedDouble(deltaHolding, 2) << " руб.\n";
            }
        }
        out_ << "\n";
    }

    out_ << "ПОЧЕМУ РЕЗУЛЬТАТ РАЗЛИЧАЕТСЯ (ФУНДАМЕНТАЛЬНЫЙ ЗАКОН УПРАВЛЕНИЯ ЗАПАСАМИ):\n";
    out_ << "   Оптимальный уровень точки заказа определяется балансом между стоимостью хранения\n";
    const double costRatio = config.holdingCostPerUnit() > 0.0
                                 ? config.profitPerUnit() / config.holdingCostPerUnit()
                                 : 0.0;
    out_ << "   и маржой потери продажи. При отношении маржи к стоимости хранения "
         << TextUtils::formatDouble(costRatio, 1)
         << ":1 дефицит обходится существенно дороже, чем содержание запаса.\n";
    out_ << "   - При низком спросе главная статья оптимизации — сокращение расходов на содержание\n";
    out_ << "     запасов (бережливый склад).\n";
    out_ << "   - При высоком спросе расход за время доставки растёт, и создание страхового буфера\n";
    out_ << "     окупается за счёт предотвращения потерянных продаж.\n\n";

    out_ << "ОБЩИЙ ВЫВОД:\n";
    for (int maxDemand : demandLevels) {
        const AggregateStats* best = findBest(maxDemand);
        if (best != nullptr) {
            out_ << "   - " << best->demandName << ": оптимален порог <= "
                 << best->threshold << " ед. (средняя прибыль "
                 << TextUtils::formatDouble(best->meanProfit, 2) << " руб.).\n";
        }
    }
    out_ << "   - Рекомендация для предприятия: использовать адаптивную стратегию управления запасами,\n";
    out_ << "     повышая порог заказа в периоды повышенного спроса и снижая его в периоды обычного спроса.\n";
    out_ << "========================================================================================\n\n";
}

void ConsoleReport::printExportSuccess(const std::string& filename) const {
    out_ << "Результаты успешно экспортированы в файл: " << filename << "\n";
}

namespace {

std::string requireValue(int argc, char* argv[], int& index, const std::string& option) {
    if (index + 1 >= argc) {
        throw std::invalid_argument("Для параметра " + option + " требуется значение");
    }
    ++index;
    return argv[index];
}

int parsePositiveInt(const std::string& text, const std::string& option) {
    std::size_t consumed = 0;
    int value = 0;
    try {
        value = std::stoi(text, &consumed);
    } catch (const std::exception&) {
        throw std::invalid_argument("Некорректное значение параметра " + option + ": " + text);
    }
    if (consumed != text.size() || value <= 0) {
        throw std::invalid_argument("Параметр " + option + " должен быть положительным целым числом");
    }
    return value;
}

std::uint64_t parseSeed(const std::string& text) {
    std::size_t consumed = 0;
    unsigned long long value = 0;
    try {
        value = std::stoull(text, &consumed);
    } catch (const std::exception&) {
        throw std::invalid_argument("Некорректное значение параметра --seed: " + text);
    }
    if (consumed != text.size()) {
        throw std::invalid_argument("Параметр --seed должен быть целым числом: " + text);
    }
    return static_cast<std::uint64_t>(value);
}

} // namespace


CliOptions CliParser::parse(int argc, char* argv[]) {
    CliOptions options;
    bool demoRequested = false;
    bool simulationRequested = false;

    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--demo") {
            demoRequested = true;
        } else if (argument == "--sim") {
            simulationRequested = true;
        } else if (argument == "--test") {
            options.runSelfTests = true;
        } else if (argument == "--experiments") {
            options.experiments = parsePositiveInt(
                requireValue(argc, argv, index, "--experiments"), "--experiments");
        } else if (argument == "--seed") {
            options.seed = parseSeed(requireValue(argc, argv, index, "--seed"));
        } else if (argument == "--output") {
            options.resultsPath = requireValue(argc, argv, index, "--output");
        } else if (argument == "--help" || argument == "-h") {
            options.showHelp = true;
        } else {
            throw std::invalid_argument("Неизвестный аргумент командной строки: " + argument);
        }
    }

    // Если явно указан хотя бы один режим, запускаем только запрошенные режимы.
    if (demoRequested || simulationRequested) {
        options.runDemo = demoRequested;
        options.runSimulation = simulationRequested;
    }

    return options;
}

void CliParser::printUsage(std::ostream& out) {
    out << "Использование: store_sim [опции]\n\n"
        << "Опции:\n"
        << "  --demo               запустить только контрольный пример (10 дней)\n"
        << "  --sim                запустить только статистическую симуляцию Монте-Карло\n"
        << "  --test               выполнить встроенные проверки корректности модели\n"
        << "  --experiments <N>    число годичных экспериментов (по умолчанию 1000)\n"
        << "  --seed <N>           начальное значение генератора случайных чисел (по умолчанию 12345)\n"
        << "  --output <path>      путь к CSV-файлу результатов (по умолчанию data/results.csv)\n"
        << "  --help, -h           показать эту справку\n\n"
        << "Без опций --demo/--sim/--test выполняются демо-пример и симуляция.\n";
}

Application::Application(CliOptions options)
    : options_(std::move(options)),
      config_(),
      demandProfiles_{
          DemandProfile("Обычный спрос U[0, 8]", 8),
          DemandProfile("Повышенный спрос U[0, 12]", 12)},
      thresholds_{10, 20, 30},
      report_(std::cout),
      csvExporter_() {}

int Application::run() {
    config_.validate();
    report_.printBanner();

    if (options_.runDemo) {
        const InventoryPolicy demoPolicy(20,
                                         config_.orderBatchSize(),
                                         config_.leadTimeDays(),
                                         config_.lastOrderDay());
        const std::vector<int> testDemands = {8, 14, 10, 12, 5, 12, 8, 11, 6, 7};
        report_.printControlExample(config_, demoPolicy, testDemands);
    }

    if (options_.runSimulation) {
        report_.printSimulationStart(options_.experiments, config_, options_.seed);

        MonteCarloEngine engine(config_, demandProfiles_, thresholds_, options_.seed);
        const std::vector<AggregateStats> results = engine.run(options_.experiments);

        report_.printComparisonTable(results);
        report_.printProfitChart(results);
        report_.printAnalyticalConclusion(results, config_);

        csvExporter_.exportToFile(options_.resultsPath, results);
        report_.printExportSuccess(options_.resultsPath);
    }

    return 0;
}

namespace {

struct SelfTestContext {
    std::ostream& out;
    int failures = 0;

    void check(bool condition, const char* description) {
        if (!condition) {
            out << "[FAIL] " << description << "\n";
            ++failures;
        }
    }

    void checkNear(double actual, double expected, double tolerance, const char* description) {
        if (std::abs(actual - expected) > tolerance) {
            out << "[FAIL] " << description << ": expected " << expected
                << ", got " << actual << "\n";
            ++failures;
        }
    }
};

} // namespace

int runSelfTests(std::ostream& out) {
    SelfTestContext test{out};

    const ModelConfig config;
    const InventoryPolicy policy(20,
                                 config.orderBatchSize(),
                                 config.leadTimeDays(),
                                 config.lastOrderDay());
    const StoreSimulator simulator(config, policy);
    const std::vector<int> controlDemands = {8, 14, 10, 12, 5, 12, 8, 11, 6, 7};

    const auto control = simulator.simulateDetailed(controlDemands);
    test.check(control.totalDemand == 93, "control: total demand");
    test.check(control.totalSales == 87, "control: total sales");
    test.check(control.totalLostSales == 6, "control: lost sales");
    test.check(control.numOrders == 2, "control: number of orders");
    test.checkNear(control.revenue, 3480.0, 1e-9, "control: revenue");
    test.checkNear(control.orderCost, 200.0, 1e-9, "control: order cost");
    test.checkNear(control.holdingCost, 168.0, 1e-9, "control: holding cost");
    test.checkNear(control.netProfit, 3112.0, 1e-9, "control: net profit");
    test.checkNear(control.averageStock, 16.8, 1e-9, "control: average stock");
    test.checkNear(control.fillRate, 100.0 * 87.0 / 93.0, 1e-9, "control: fill rate");
    test.check(control.dailyRecords.size() == 10, "control: daily records count");

    test.check(control.dailyRecords[1].orderPlaced, "control: order on day 2");
    test.check(control.dailyRecords[1].orderArrivalDay == 5, "control: arrival day 5");
    test.check(control.dailyRecords[6].orderPlaced, "control: order on day 7");
    test.check(control.dailyRecords[6].orderArrivalDay == 10, "control: arrival day 10");

    test.check(control.dailyRecords[4].delivery == 40, "control: delivery on day 5");
    test.check(control.dailyRecords[9].delivery == 40, "control: delivery on day 10");
    test.check(control.dailyRecords[3].lostSales == 4, "control: lost sales on day 4");
    test.check(control.dailyRecords[8].lostSales == 2, "control: lost sales on day 9");

    test.check(!control.dailyRecords[2].orderPlaced, "control: blocked order on day 3");
    test.check(!control.dailyRecords[3].orderPlaced, "control: blocked order on day 4");
    test.check(!control.dailyRecords[7].orderPlaced, "control: blocked order on day 8");
    test.check(!control.dailyRecords[8].orderPlaced, "control: blocked order on day 9");

    test.check(policy.shouldOrder(1, 20, false), "policy: order at threshold");
    test.check(!policy.shouldOrder(1, 21, false), "policy: no order above threshold");
    test.check(!policy.shouldOrder(1, 0, true), "policy: no order while in transit");
    test.check(!policy.shouldOrder(363, 0, false), "policy: no order after last order day");

    const DemandProfile normalDemand("Обычный спрос U[0, 8]", 8);
    test.check(normalDemand.maxDemand() == 8, "demand: max demand");
    test.checkNear(normalDemand.meanDemand(), 4.0, 1e-9, "demand: mean demand");

    MonteCarloEngine engine(config,
                            {normalDemand, DemandProfile("Повышенный спрос U[0, 12]", 12)},
                            {10, 20, 30},
                            12345ULL);
    const auto firstRun = engine.run(20);
    const auto secondRun = engine.run(20);

    test.check(firstRun.size() == 6, "monte carlo: six variants");
    test.check(secondRun.size() == 6, "monte carlo: deterministic variant count");
    for (std::size_t i = 0; i < firstRun.size(); ++i) {
        test.check(firstRun[i].numExperiments == 20, "monte carlo: experiment count");
        test.check(firstRun[i].stdProfit >= 0.0, "monte carlo: non-negative std");
        test.checkNear(firstRun[i].meanProfit, secondRun[i].meanProfit, 1e-9,
                       "monte carlo: deterministic mean profit");
    }

    if (test.failures == 0) {
        out << "Все тесты пройдены успешно.\n";
        return 0;
    }

    out << "Провалено тестов: " << test.failures << "\n";
    return 1;
}

} // namespace storesim
