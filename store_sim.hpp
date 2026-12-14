#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <random>
#include <string>
#include <vector>

namespace storesim {

/**
 * Параметры имитационной модели магазина.
 *
 * Класс является неизменяемым после создания value-объектом: все поля
 * задаются в конструкторе, а доступ к ним осуществляется через getter'ы.
 */
class ModelConfig {
public:
    static constexpr int kDefaultTotalDays = 365;
    static constexpr int kDefaultInitialStock = 40;
    static constexpr int kDefaultOrderBatchSize = 40;
    static constexpr int kDefaultLeadTimeDays = 3;
    static constexpr int kDefaultLastOrderDay = 362;
    static constexpr double kDefaultProfitPerUnit = 40.0;
    static constexpr double kDefaultOrderFixedCost = 100.0;
    static constexpr double kDefaultHoldingCostPerUnit = 1.0;

    ModelConfig() = default;

    ModelConfig(int totalDays,
                int initialStock,
                int orderBatchSize,
                int leadTimeDays,
                int lastOrderDay,
                double profitPerUnit,
                double orderFixedCost,
                double holdingCostPerUnit);

    int totalDays() const noexcept { return totalDays_; }
    int initialStock() const noexcept { return initialStock_; }
    int orderBatchSize() const noexcept { return orderBatchSize_; }
    int leadTimeDays() const noexcept { return leadTimeDays_; }
    int lastOrderDay() const noexcept { return lastOrderDay_; }
    double profitPerUnit() const noexcept { return profitPerUnit_; }
    double orderFixedCost() const noexcept { return orderFixedCost_; }
    double holdingCostPerUnit() const noexcept { return holdingCostPerUnit_; }

    /// Проверяет согласованность параметров, выбрасывает std::invalid_argument.
    void validate() const;

private:
    int totalDays_ = kDefaultTotalDays;
    int initialStock_ = kDefaultInitialStock;
    int orderBatchSize_ = kDefaultOrderBatchSize;
    int leadTimeDays_ = kDefaultLeadTimeDays;
    int lastOrderDay_ = kDefaultLastOrderDay;
    double profitPerUnit_ = kDefaultProfitPerUnit;
    double orderFixedCost_ = kDefaultOrderFixedCost;
    double holdingCostPerUnit_ = kDefaultHoldingCostPerUnit;
};

/**
 * Пороговая стратегия пополнения запасов.
 *
 * Инкапсулирует правило: заказ оформляется вечером дня t, если t не позже
 * lastOrderDay, на складе нет заказа в пути и остаток не превышает threshold.
 */
class InventoryPolicy {
public:
    InventoryPolicy(int threshold, int batchSize, int leadTimeDays, int lastOrderDay);

    int threshold() const noexcept { return threshold_; }
    int batchSize() const noexcept { return batchSize_; }
    int leadTimeDays() const noexcept { return leadTimeDays_; }
    int lastOrderDay() const noexcept { return lastOrderDay_; }

    bool shouldOrder(int day, int closingStock, bool orderInTransit) const noexcept;

private:
    int threshold_;
    int batchSize_;
    int leadTimeDays_;
    int lastOrderDay_;
};



/**
 * Профиль покупательского спроса.
 *
 * Задаёт равномерное дискретное распределение U[0, maxDemand] и умеет
 * генерировать последовательность суточного спроса заданной длины.
 */
class DemandProfile {
public:
    DemandProfile(std::string name, int maxDemand);

    const std::string& name() const noexcept { return name_; }
    int maxDemand() const noexcept { return maxDemand_; }
    double meanDemand() const noexcept { return maxDemand_ / 2.0; }

    std::vector<int> generateSeries(std::mt19937_64& rng, int days) const;

private:
    std::string name_;
    int maxDemand_;
};



/// Подробная запись об одном дне моделирования (для контрольного примера).
struct DailyRecord {
    int day = 0;
    int delivery = 0;
    int morningStock = 0;
    int demand = 0;
    int sold = 0;
    int lostSales = 0;
    int closingStock = 0;
    double holdingCost = 0.0;
    double orderCost = 0.0;
    double dailyProfit = 0.0;
    double cumulativeProfit = 0.0;

    bool orderPlaced = false;
    int orderNumber = 0;
    int orderArrivalDay = -1;
    bool orderInTransit = false;
    std::string orderStatus;
};




/// Результаты одного прогона модели за заданный горизонт.
struct SimulationResult {
    int totalDemand = 0;
    int totalSales = 0;
    int totalLostSales = 0;
    int numOrders = 0;

    double revenue = 0.0;
    double orderCost = 0.0;
    double holdingCost = 0.0;
    double netProfit = 0.0;
    double averageStock = 0.0;
    double fillRate = 0.0;

    std::vector<DailyRecord> dailyRecords;
};




/**
 * Имитатор работы магазина на заданном горизонте.
 *
 * Получает параметры модели и пороговую стратегию, а на вход методам
 * simulate()/simulateDetailed() — уже сгенерированную последовательность
 * спроса. Это позволяет применять Common Random Numbers: один и тот же
 * вектор спроса подаётся на вход разным стратегиям.
 */
class StoreSimulator {
public:
    StoreSimulator(ModelConfig config, InventoryPolicy policy);

    /// Имитация без сохранения посуточных записей (используется в Монте-Карло).
    SimulationResult simulate(const std::vector<int>& demandSeries) const;

    /// Имитация с сохранением посуточных записей (используется в демо-примере).
    SimulationResult simulateDetailed(const std::vector<int>& demandSeries) const;

    const ModelConfig& config() const noexcept { return config_; }
    const InventoryPolicy& policy() const noexcept { return policy_; }

private:
    SimulationResult run(const std::vector<int>& demandSeries, bool collectDaily) const;

    ModelConfig config_;
    InventoryPolicy policy_;
};



/// Агрегированная статистика по серии экспериментов для одного варианта.
struct AggregateStats {
    std::string demandName;
    int maxDemand = 0;
    int threshold = 0;
    int numExperiments = 0;

    double meanProfit = 0.0;
    double meanLostSales = 0.0;
    double meanAvgStock = 0.0;
    double meanOrders = 0.0;
    double meanSales = 0.0;
    double meanDemand = 0.0;
    double meanFillRate = 0.0;
    double meanRevenue = 0.0;
    double meanOrderCost = 0.0;
    double meanHoldingCost = 0.0;

    double stdProfit = 0.0;
};




/**
 * Движок статистического моделирования методом Монте-Карло.
 *
 * Для каждого профиля спроса и каждого числа экспериментов генерирует
 * последовательность спроса и прогоняет её через все пороговые стратегии
 * (Common Random Numbers), после чего усредняет показатели.
 */
class MonteCarloEngine {
public:
    MonteCarloEngine(ModelConfig config,
                     std::vector<DemandProfile> demandProfiles,
                     std::vector<int> thresholds,
                     std::uint64_t seed);

    std::vector<AggregateStats> run(int numExperiments);

private:
    ModelConfig config_;
    std::vector<DemandProfile> demandProfiles_;
    std::vector<int> thresholds_;
    std::uint64_t seed_;
};



/// Вспомогательные функции для выравнивания UTF-8 строк и форматирования.
class TextUtils {
public:
    static std::size_t utf8Length(const std::string& str);
    static std::string padRight(const std::string& str, std::size_t width);
    static std::string padLeft(const std::string& str, std::size_t width);
    static std::string formatDouble(double value, int precision);
};




/**
 * Формирует текстовое представление результатов в консоли:
 * баннер, контрольный пример, сравнительные таблицы, диаграмму и выводы.
 */
class ConsoleReport {
public:
    explicit ConsoleReport(std::ostream& out);

    void printBanner() const;
    void printSimulationStart(int numExperiments, const ModelConfig& config, std::uint64_t seed) const;
    void printControlExample(const ModelConfig& config,
                             const InventoryPolicy& policy,
                             const std::vector<int>& testDemands) const;
    void printComparisonTable(const std::vector<AggregateStats>& results) const;
    void printProfitChart(const std::vector<AggregateStats>& results) const;
    void printAnalyticalConclusion(const std::vector<AggregateStats>& results,
                                   const ModelConfig& config) const;
    void printExportSuccess(const std::string& filename) const;

private:
    std::ostream& out_;
};




/// Экспортирует агрегированные результаты моделирования в CSV-файл.
class CsvExporter {
public:
    void exportToFile(const std::string& filename,
                      const std::vector<AggregateStats>& results) const;
};



/// Параметры запуска программы, полученные из командной строки.
struct CliOptions {
    int experiments = 1000;
    std::uint64_t seed = 12345ULL;
    bool runDemo = true;
    bool runSimulation = true;
    bool runSelfTests = false;
    bool showHelp = false;
    std::string resultsPath = "data/results.csv";
};

/// Разбор аргументов командной строки и вывод справки.
class CliParser {
public:
    static CliOptions parse(int argc, char* argv[]);
    static void printUsage(std::ostream& out);
};




/**
 * Сценарий работы приложения: связывает парсер аргументов, имитатор,
 * движок Монте-Карло, консольный отчёт и экспорт CSV.
 */
class Application {
public:
    explicit Application(CliOptions options);

    int run();

private:
    CliOptions options_;
    ModelConfig config_;
    std::vector<DemandProfile> demandProfiles_;
    std::vector<int> thresholds_;
    ConsoleReport report_;
    CsvExporter csvExporter_;
};

/// Запускает встроенные проверки корректности модели.
/// Возвращает 0 при успехе и число проваленных проверок при ошибке.
int runSelfTests(std::ostream& out);

} // namespace storesim
