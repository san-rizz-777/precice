#ifndef PRECICE_NO_MPI

#include <precice/precice.hpp>
#include <thread>
#include <vector>
#include "testing/Testing.hpp"

BOOST_AUTO_TEST_SUITE(Integration)
BOOST_AUTO_TEST_SUITE(Serial)
BOOST_AUTO_TEST_SUITE(ThreadSafety)

// Tests that multiple threads can call writeData simultaneously on SolverOne
// without crashing or corrupting internal state.
PRECICE_TEST_SETUP("SolverOne"_on(1_rank), "SolverTwo"_on(1_rank))
BOOST_AUTO_TEST_CASE(ConcurrentWriteData)
{
  PRECICE_TEST();

  precice::Participant interface(context.name, context.config(), context.rank, context.size);

  if (context.isNamed("SolverOne")) {
    auto   meshName = "MeshOne";
    double pos[3]   = {0.0, 0.0, 0.0};
    auto   vertexID = interface.setMeshVertex(meshName, pos);

    interface.initialize();

    while (interface.isCouplingOngoing()) {
      double dt = interface.getMaxTimeStepSize();

      // Spawn 4 threads all writing data concurrently — with the global
      // mutex in place none of these should race or corrupt state.
      std::vector<std::thread> threads;
      for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&interface, &meshName, &vertexID]() {
          std::vector<double>            data = {1.0, 0.0, 0.0};
          std::vector<precice::VertexID> ids  = {vertexID};
          interface.writeData(meshName, "Forces", ids, data);
        });
      }
      for (auto &t : threads) {
        t.join();
      }

      interface.advance(dt);
    }

    interface.finalize();

  } else {
    BOOST_TEST(context.isNamed("SolverTwo"));

    auto   meshName = "MeshTwo";
    double pos[3]   = {0.0, 0.0, 0.0};
    auto   vertexID = interface.setMeshVertex(meshName, pos);

    interface.initialize();

    while (interface.isCouplingOngoing()) {
      double dt = interface.getMaxTimeStepSize();

      std::vector<double>            data(3, 0.0);
      std::vector<precice::VertexID> ids = {vertexID};
      interface.readData(meshName, "Forces", ids, dt, data);

      std::vector<double> velocities = {0.0, 0.0, 0.0};
      interface.writeData(meshName, "Velocities", ids, velocities);

      interface.advance(dt);
    }

    interface.finalize();
  }
}

// Tests that multiple threads can call readData simultaneously on SolverTwo
// without corrupting the output buffers.
PRECICE_TEST_SETUP("SolverOne"_on(1_rank), "SolverTwo"_on(1_rank))
BOOST_AUTO_TEST_CASE(ConcurrentReadData)
{
  PRECICE_TEST();

  precice::Participant interface(context.name, context.config(), context.rank, context.size);

  if (context.isNamed("SolverOne")) {
    auto   meshName = "MeshOne";
    double pos[3]   = {0.0, 0.0, 0.0};
    auto   vertexID = interface.setMeshVertex(meshName, pos);

    interface.initialize();

    while (interface.isCouplingOngoing()) {
      double dt = interface.getMaxTimeStepSize();

      std::vector<double>            forces = {1.0, 0.0, 0.0};
      std::vector<precice::VertexID> ids    = {vertexID};
      interface.writeData(meshName, "Forces", ids, forces);

      interface.advance(dt);
    }

    interface.finalize();

  } else {
    BOOST_TEST(context.isNamed("SolverTwo"));

    auto   meshName = "MeshTwo";
    double pos[3]   = {0.0, 0.0, 0.0};
    auto   vertexID = interface.setMeshVertex(meshName, pos);

    interface.initialize();

    while (interface.isCouplingOngoing()) {
      double dt = interface.getMaxTimeStepSize();

      // Spawn 4 threads all reading data concurrently — with shared_lock
      // these should all proceed without blocking each other.
      std::vector<std::thread> threads;
      for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&interface, &meshName, &vertexID, dt]() {
          std::vector<double>            data(3, 0.0);
          std::vector<precice::VertexID> ids = {vertexID};
          interface.readData(meshName, "Forces", ids, dt, data);
        });
      }
      for (auto &t : threads) {
        t.join();
      }

      std::vector<double>            velocities = {0.0, 0.0, 0.0};
      std::vector<precice::VertexID> ids        = {vertexID};
      interface.writeData(meshName, "Velocities", ids, velocities);

      interface.advance(dt);
    }

    interface.finalize();
  }
}

BOOST_AUTO_TEST_SUITE_END() // ThreadSafety
BOOST_AUTO_TEST_SUITE_END() // Serial
BOOST_AUTO_TEST_SUITE_END() // Integration

#endif // PRECICE_NO_MPI
